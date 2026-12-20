#include "ready_schedule.hpp"
#include "frame_model.hpp"
#include "controller_replay.hpp"
#include "admission_replay.hpp"
#include "frame_replay.hpp"
#include "normal_frame_trace.hpp"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace {
cfg_t load_config(const std::filesystem::path& path) {
    std::ifstream stream(path);
    std::string hex;
    std::uint32_t words[106]{};
    if (!(stream >> hex) || hex.size() > 848) throw std::runtime_error("invalid packed config");
    for (unsigned i = 0; !hex.empty(); ++i) {
        const auto take = std::min<std::size_t>(8, hex.size());
        words[105 - i] = std::stoul(hex.substr(hex.size() - take), nullptr, 16);
        hex.resize(hex.size() - take);
    }
    cfg_t cfg{};
    static_assert(sizeof(cfg) == sizeof(words));
    std::memcpy(&cfg, words, sizeof(cfg));
    return cfg;
}

std::vector<std::uint64_t> load_pixels(const std::filesystem::path& path, const cfg_t& config) {
    std::ifstream in(path);
    std::vector<std::uint64_t> pixels;
    for (std::uint64_t pixel; in >> std::hex >> pixel;) pixels.push_back(pixel);
    if (!in.eof() || pixels.empty()) throw std::runtime_error("invalid pixel stream");
    const auto packed = config.native_420 != 0 || config.native_422 != 0;
    if (config.pic_width < 1 || config.pic_height < 1 ||
        pixels.size() != (static_cast<std::size_t>(config.pic_width) >> packed) * config.pic_height)
        throw std::runtime_error("pixel count does not match frame geometry");
    return pixels;
}

class EncoderStimulus final : public dsc_chronon::FrameStimulus {
public:
    EncoderStimulus(cfg_t config, std::vector<std::uint64_t> pixels,
                    const std::filesystem::path& directory, dsc_test::ReadySchedule schedule)
        : config_(config), pixels_(std::move(pixels)), schedule_(schedule), payload_(directory / "payload.bin", std::ios::binary),
          pps_(directory / "pps.bin", std::ios::binary), chunks_(directory / "chunks.txt"),
          trace_(directory / "ports.tsv"), slice_trace_(directory / "slice-registers.tsv"),
          serializer_trace_(directory / "frame-serializer.tsv"), controller_trace_(directory / "controller-inputs.tsv") {
        if (schedule_.start_probe) {
            admission_trace_.open(directory / "admission.tsv");
            if (!admission_trace_) throw std::runtime_error("cannot open admission trace");
        }
        if (schedule_.normal_probe) {
            normal_trace_.open(directory / "normal-frame.tsv");
            if (!normal_trace_) throw std::runtime_error("cannot open normal frame trace");
            dsc_test::NormalFrameTrace::header(normal_trace_);
        }
        good();
    }

    dsc::FrameInputs drive(unsigned edge) const override {
        dsc::FrameInputs pins{};
        if (edge == 0) return pins;
        const auto cycle = edge - 1;
        pins.rst_n = true;
        pins.cfg_valid = !configured_ && (!schedule_.start_probe || cycle >= schedule_.start_probe->configure_at);
        pins.config = config_;
        pins.pps_ready = schedule_.pps.ready(cycle);
        pins.start_valid = schedule_.start_probe ? schedule_.start_probe->start_valid(cycle, start_accepted_)
                                                 : configured_ && pps_bytes_ == 128 && !start_accepted_;
        pins.pixel_valid = start_accepted_ && fed_ < pixels_.size();
        pins.pixel = fed_ < pixels_.size() ? pixels_[fed_] : 0;
        pins.out_ready = schedule_.payload.ready(cycle);
        pins.chunk_ready = schedule_.chunk.ready(cycle);
        return pins;
    }

    bool capture(unsigned edge, const dsc::FrameInputs& pins, const dsc::FramePorts& ports,
                 const std::array<dsc_chronon::SliceObservation, 2>& slices) override {
        if (edge == 0) return false;
        const auto cycle = edge - 1;
        const auto& output = ports.output;
        trace_ << cycle << ' ' << pins.cfg_valid << ' ' << pins.pps_ready << ' '
               << pins.start_valid << ' ' << pins.pixel_valid << ' ' << pins.pixel << ' '
               << pins.out_ready << ' ' << pins.chunk_ready << ' ' << ports.cfg_ready << ' '
               << ports.start_ready << ' ' << ports.pixel_ready << ' ' << ports.pps_valid << ' '
               << +ports.pps_data << ' ' << output.out_valid << ' ' << +output.out_keep << ' '
               << output.out_data << ' ' << output.chunk_valid << ' ' << output.chunk_bytes << ' '
               << output.frame_done << ' ' << ports.error << ' ' << +ports.error_code;
        for (std::size_t i = 0; i < slices.size(); ++i) {
            const auto& read = ports.slice_ports[i];
            trace_ << ' ' << read.recon_valid << ' ' << read.recon_x << ' ' << read.recon_y;
            for (auto component : read.recon) trace_ << ' ' << component;
            trace_ << ' ' << ports.peak[i];

            const auto& slice = slices[i];
            const auto& pos = slice.position;
            const auto& pin = slice.pins;
            slice_trace_ << cycle << ' ' << i << ' ' << pos.phase << ' ' << pos.group_base << ' '
                         << pos.row << ' ' << pos.sample_index;
            for (auto value : slice.registers) slice_trace_ << ' ' << value;
            slice_trace_ << ' ' << pin.config_ready << ' ' << pin.start_ready << ' '
                         << pin.pixel_ready << ' ' << pin.done << ' ' << pin.out_valid << ' '
                         << +pin.out_data << ' ' << pin.chunk_valid << ' ' << pin.chunk_bytes << ' '
                         << slice.bytes_generated << ' ' << +pin.error_code << '\n';
            // The received slice state corresponds to the request applied at the previous edge.
            if (cycle > 0 && slice.applied_controller) {
                const auto& ctl = *slice.applied_controller;
                controller_trace_ << cycle - 1 << ' ' << i << ' ' << ctl.start << ' ' << ctl.line_full
                                  << ' ' << ctl.prediction_valid << ' ' << ctl.mux_push_ready << ' '
                                  << ctl.mux_drained << ' ' << ctl.drain_complete << ' '
                                  << ctl.output_drained << ' ' << ctl.fault << '\n';
            }
        }
        trace_ << '\n';
        serializer_trace_ << cycle << ' ' << ports.serializer.active << ' '
                          << ports.serializer.chunk_position << ' ' << ports.serializer.chunk_length << ' '
                          << output.out_valid << ' ' << pins.out_ready << ' ' << +output.out_keep << '\n';
        if (admission_trace_.is_open())
            admission_trace_ << cycle << ' ' << pins.cfg_valid << ' ' << ports.cfg_ready
                             << ' ' << ports.configured << ' ' << ports.schedule.frame_active
                             << ' ' << pins.start_valid << ' ' << ports.start_ready
                             << ' ' << ports.pps_valid << ' ' << ports.error
                             << ' ' << ports.pixel_ready << '\n';
        if (normal_trace_.is_open())
            dsc_chronon::capture_normal_frame(normal_trace_, cycle, ports, slices);
        if (ports.error)
            throw std::runtime_error("encoder fault at cycle " + std::to_string(cycle) +
                                     " code=" + std::to_string(ports.error_code));

        configured_ |= pins.cfg_valid && ports.cfg_ready;
        if (pins.start_valid && ports.start_ready && !start_accepted_)
            start_accepted_ = cycle;
        fed_ += pins.pixel_valid && ports.pixel_ready;
        if (pins.pps_ready && ports.pps_valid) {
            pps_.put(static_cast<char>(ports.pps_data));
            ++pps_bytes_;
        }
        if (pins.out_ready && output.out_valid) {
            for (int lane = 3; lane >= 0; --lane)
                if (output.out_keep & (1u << lane)) {
                    payload_.put(static_cast<char>(output.out_data >> (lane * 8)));
                    ++bytes_;
                }
        }
        if (pins.chunk_ready && output.chunk_valid) {
            chunks_ << output.chunk_bytes << '\n';
            ++chunk_count_;
        }
        if (output.frame_done && (fed_ != pixels_.size() || pps_bytes_ != 128))
            throw std::runtime_error("frame completed before input transaction finished");
        return output.frame_done;
    }

    void finish(const dsc_chronon::FrameModel& model) {
        payload_.close();
        pps_.close();
        chunks_.close();
        trace_.close();
        slice_trace_.close();
        serializer_trace_.close();
        controller_trace_.close();
        if (normal_trace_.is_open()) {
            normal_trace_.close();
            if (!normal_trace_) throw std::runtime_error("normal frame trace I/O failed");
        }
        if (admission_trace_.is_open()) {
            admission_trace_.close();
            if (!admission_trace_) throw std::runtime_error("admission trace I/O failed");
        }
        good();
        std::cout << "{\"cycles\":" << (model.hardware_edges() - 1) << ",\"pixels\":" << fed_
                  << ",\"bytes\":" << bytes_ << ",\"chunks\":" << chunk_count_
                  << ",\"pps_bytes\":" << pps_bytes_ << ",\"runtime\":\"Chronon\""
                  << ",\"chronon_ticks\":" << model.scheduler_ticks()
                  << ",\"chronon_phase_batch\":" << model.phase_batch
                  << ",\"chronon_parallel_batches\":" << model.parallel_batches()
                  << ",\"chronon_units\":" << model.native_units()
                  << ",\"chronon_channels\":" << model.native_channels()
                  << ",\"chronon_frame_evaluations\":" << model.hardware_edges()
                  << ",\"chronon_slice_commits\":[" << model.slice_commits(0) << ',' << model.slice_commits(1)
                  << "],\"chronon_controller_commits\":[" << model.controller_commits(0) << ','
                  << model.controller_commits(1) << "]}\n";
    }

private:
    void good() const {
        if (!payload_ || !pps_ || !chunks_ || !trace_ || !slice_trace_ || !serializer_trace_ || !controller_trace_)
            throw std::runtime_error("encoder output file I/O failed");
    }

    cfg_t config_{};
    std::vector<std::uint64_t> pixels_;
    dsc_test::ReadySchedule schedule_;
    std::ofstream payload_, pps_, chunks_, trace_, slice_trace_, serializer_trace_, controller_trace_;
    unsigned fed_{}, pps_bytes_{}, chunk_count_{}, bytes_{};
    std::ofstream admission_trace_, normal_trace_;
    bool configured_{};
    std::optional<unsigned> start_accepted_;
};

class AdmissionStimulus final : public dsc_chronon::FrameStimulus {
public:
    AdmissionStimulus(cfg_t good, cfg_t bad, std::vector<dsc_test::AdmissionDrive> drives)
        : configs_{cfg_t{}, good, bad}, drives_(std::move(drives)) {}

    dsc::FrameInputs drive(unsigned edge) const override {
        dsc::FrameInputs pins{};
        if (!edge) return pins;
        const auto& request = drives_.at(edge - 1);
        pins.rst_n = true;
        pins.cfg_valid = request.config != 0;
        pins.config = configs_[request.config];
        pins.pps_ready = request.pps_ready;
        pins.start_valid = request.start_valid;
        return pins;
    }

    bool capture(unsigned edge, const dsc::FrameInputs& pins, const dsc::FramePorts& ports,
                 const std::array<dsc_chronon::SliceObservation, 2>&) override {
        if (!edge) return false;
        std::cout << edge - 1 << ' ' << pins.cfg_valid << ' ' << ports.cfg_ready << ' '
                  << ports.configured << ' ' << ports.schedule.frame_active << ' '
                  << pins.start_valid << ' ' << ports.start_ready << ' ' << ports.pps_valid << ' '
                  << ports.error << ' ' << ports.pixel_ready << ' ' << pins.pps_ready << ' '
                  << +ports.error_code << '\n';
        return edge == drives_.size();
    }

private:
    std::array<cfg_t, 3> configs_;
    std::vector<dsc_test::AdmissionDrive> drives_;
};

class FrameReplayStimulus final : public dsc_chronon::FrameStimulus {
public:
    FrameReplayStimulus(cfg_t first, cfg_t second, std::vector<dsc_test::FrameReplayDrive> drives)
        : configs_{cfg_t{}, first, second}, drives_(std::move(drives)) {}

    dsc::FrameInputs drive(unsigned edge) const override {
        if (!edge) return {};
        const auto& row = drives_.at(edge - 1);
        dsc::FrameInputs pins{};
        pins.rst_n = row.rst_n;
        pins.cfg_valid = row.config != 0;
        pins.config = configs_[row.config];
        pins.pps_ready = row.pps_ready;
        pins.start_valid = row.start_valid;
        pins.pixel_valid = row.pixel_valid;
        pins.pixel = row.pixel;
        pins.out_ready = row.out_ready;
        pins.chunk_ready = row.chunk_ready;
        return pins;
    }

    bool capture(unsigned edge, const dsc::FrameInputs&, const dsc::FramePorts& ports,
                 const std::array<dsc_chronon::SliceObservation, 2>&) override {
        if (!edge) return false;
        const auto& output = ports.output;
        dsc_test::write_frame_replay_sample(std::cout, edge - 1,
            {ports.cfg_ready, ports.start_ready, ports.pixel_ready, ports.pps_valid, ports.pps_data,
             output.out_valid, output.out_keep, output.out_data, output.chunk_valid, output.chunk_bytes,
             output.frame_done, ports.error, ports.error_code});
        return edge == drives_.size();
    }

private:
    std::array<cfg_t, 3> configs_;
    std::vector<dsc_test::FrameReplayDrive> drives_;
};

class ErrorStimulus final : public dsc_chronon::FrameStimulus {
public:
    ErrorStimulus(cfg_t good, cfg_t bad, std::vector<dsc_test::ErrorDrive> drives)
        : configs_{cfg_t{}, good, bad}, drives_(std::move(drives)) {}

    dsc::FrameInputs drive(unsigned edge) const override {
        dsc::FrameInputs pins{};
        if (!edge) return pins;
        const auto& request = drives_.at(edge - 1);
        pins.rst_n = true;
        pins.cfg_valid = request.config != 0;
        pins.config = configs_[request.config];
        pins.pps_ready = request.pps_ready;
        pins.start_valid = request.start_valid;
        pins.pixel_valid = request.pixel_valid;
        pins.pixel = request.pixel;
        pins.out_ready = request.out_ready;
        pins.chunk_ready = request.chunk_ready;
        return pins;
    }

    bool capture(unsigned edge, const dsc::FrameInputs& pins, const dsc::FramePorts& ports,
                 const std::array<dsc_chronon::SliceObservation, 2>&) override {
        if (!edge) return false;
        std::cout << edge - 1 << ' ' << pins.cfg_valid << ' ' << ports.cfg_ready << ' '
                  << ports.configured << ' ' << ports.schedule.frame_active << ' '
                  << pins.start_valid << ' ' << ports.start_ready << ' ' << pins.pps_ready << ' '
                  << ports.pps_valid << ' ' << pins.pixel_valid << ' ' << ports.pixel_ready << ' '
                  << ports.error << ' ' << +ports.error_code;
        for (const bool source : ports.fault_sources) std::cout << ' ' << source;
        std::array<std::uint32_t, 106> retained;
        static_assert(sizeof(retained) == sizeof(cfg_t));
        std::memcpy(retained.data(), &ports.retained_config, sizeof(retained));
        std::cout << ' ' << +ports.slice_ports[0].error_code << ' ' << +ports.slice_ports[1].error_code
                  << ' ' << dsc_test::config_hash(retained.data(), false) << '\n';
        return edge == drives_.size();
    }

private:
    std::array<cfg_t, 3> configs_;
    std::vector<dsc_test::ErrorDrive> drives_;
};
}

int main(int argc, char** argv) {
    try {
        if (argc == 4 && std::string_view(argv[1]) == "controller-replay")
            return dsc_chronon::replay_controller(argv[2], argv[3]);
        if (argc == 6 && std::string_view(argv[1]) == "admission-replay") {
            AdmissionStimulus stimulus(load_config(argv[3]), load_config(argv[4]),
                                       dsc_test::admission_drives(argv[5]));
            dsc_chronon::FrameModel model(argv[2]);
            model.encode(stimulus);
            return 0;
        }
        if (argc == 6 && std::string_view(argv[1]) == "frame-replay") {
            FrameReplayStimulus stimulus(load_config(argv[3]), load_config(argv[4]),
                                        dsc_test::frame_replay_drives(argv[5]));
            dsc_chronon::FrameModel model(argv[2]);
            model.encode(stimulus);
            return 0;
        }
        if (argc == 6 && std::string_view(argv[1]) == "error-replay") {
            ErrorStimulus stimulus(load_config(argv[3]), load_config(argv[4]), dsc_test::error_drives(argv[5]));
            dsc_chronon::FrameModel model(argv[2]);
            model.encode(stimulus);
            return 0;
        }
        if ((argc < 5 || argc > 7) || std::string_view(argv[1]) != "encode-frame") return 2;
        const auto config = load_config(argv[2]);
        const std::filesystem::path directory = argv[4];
        std::filesystem::create_directories(directory);
        const auto schedule = argc == 7 ? dsc_test::ReadySchedule::load(argv[6]) : dsc_test::ReadySchedule{};
        EncoderStimulus stimulus(config, load_pixels(argv[3], config), directory, schedule);
        dsc_chronon::FrameModel model(argc >= 6 ? argv[5] : DSC_CHRONON_CONFIG);
        model.encode(stimulus);
        model.write_activity(directory / "instance-activity.json");
        stimulus.finish(model);
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
