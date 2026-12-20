#include "Vdsce_frame_top.h"
#include "scheduler_trace.hpp"
#include "ready_schedule.hpp"
#include "admission_replay.hpp"
#include "frame_replay.hpp"
#include <array>
#include <algorithm>
#include <bitset>
#include <cstdint>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <memory>
#include <optional>
#include <utility>
#include <stdexcept>
#include <string>
#include <vector>
#include "module_probes.hpp"
#include "pqr_history.hpp"
#include "normal_frame_rtl.hpp"
#if VM_COVERAGE
#include "verilated_cov.h"
#endif

namespace {
template<std::size_t N>
std::array<std::uint32_t, (N + 31) / 32> hex_word(std::string text) {
    std::array<std::uint32_t, (N + 31) / 32> result{};
    if (text.size() > (N + 3) / 4) throw std::runtime_error("config exceeds port width");
    for (unsigned chunk = 0; !text.empty(); ++chunk) {
        const auto n = std::min<std::size_t>(8, text.size());
        result[chunk] = std::stoul(text.substr(text.size() - n), nullptr, 16);
        text.resize(text.size() - n);
    }
    return result;
}

struct Results {
    std::vector<std::uint8_t> pps;
    std::vector<std::uint8_t> bytes;
    std::vector<unsigned> chunks;
    unsigned cycles{};
    std::size_t pixels{};
    std::uint64_t port_trace{14695981039346656037ull};

    void observe(std::uint32_t value) {
        for (unsigned i = 0; i < 4; ++i) {
            port_trace ^= (value >> (8 * i)) & 0xffu;
            port_trace *= 1099511628211ull;
        }
    }
};

using Design = Vdsce_frame_top;

void reset(Design& dut) {
    dut.rst_n = false;
    dut.clk = false;
    dut.eval();
    dut.clk = true;
    dut.eval();
    dut.clk = false;
    dut.eval();
    dut.rst_n = true;
}

using ConfigChoices = std::array<std::array<std::uint32_t, 106>, 3>;

ConfigChoices replay_configs(const char* good, const char* bad) {
    ConfigChoices configs{};
    for (unsigned i = 1; i < configs.size(); ++i) {
        std::ifstream stream(i == 1 ? good : bad);
        std::string packed;
        if (!(stream >> packed)) throw std::runtime_error("cannot read admission configuration");
        configs[i] = hex_word<3392>(packed);
    }
    return configs;
}

void save_coverage(Design& dut, const char* path) {
#if VM_COVERAGE
    dut.contextp()->coveragep()->write(path);
#else
    (void)dut;
    (void)path;
#endif
}

int replay_admission(const char* good, const char* bad, const char* input, const char* coverage) {
    const auto configs = replay_configs(good, bad);
    auto dut = std::make_unique<Design>();
    reset(*dut);
    const auto drives = dsc_test::admission_drives(input);
    for (unsigned cycle = 0; cycle < drives.size(); ++cycle) {
        const auto& drive = drives[cycle];
        dut->clk = false;
        dut->cfg_valid = drive.config != 0;
        std::copy(configs[drive.config].begin(), configs[drive.config].end(), dut->cfg_payload.data());
        dut->pps_ready = drive.pps_ready;
        dut->start_valid = drive.start_valid;
        dut->eval();
        capture_admission(std::cout, *dut, cycle, true);
        dut->clk = true;
        dut->eval();
    }
    save_coverage(*dut, coverage);
    return 0;
}

int replay_frame(const char* first, const char* second, const char* input) {
    const auto configs = replay_configs(first, second);
    auto dut = std::make_unique<Design>();
    reset(*dut);
    const auto drives = dsc_test::frame_replay_drives(input);
    for (unsigned cycle = 0; cycle < drives.size(); ++cycle) {
        const auto& row = drives[cycle];
        dut->clk = false;
        dut->rst_n = row.rst_n;
        dut->cfg_valid = row.config != 0;
        std::copy(configs[row.config].begin(), configs[row.config].end(), dut->cfg_payload.data());
        dut->pps_ready = row.pps_ready;
        dut->start_valid = row.start_valid;
        dut->pixel_valid = row.pixel_valid;
        dut->pixel_data = row.pixel;
        dut->out_ready = row.out_ready;
        dut->chunk_ready = row.chunk_ready;
        dut->eval();
        dsc_test::write_frame_replay_sample(std::cout, cycle,
            {bool(dut->cfg_ready), bool(dut->start_ready), bool(dut->pixel_ready),
             bool(dut->pps_valid), dut->pps_data, bool(dut->out_valid), dut->out_keep,
             dut->out_data, bool(dut->chunk_valid), dut->chunk_bytes, bool(dut->frame_done),
             bool(dut->error_valid), dut->error_code});
        dut->clk = true;
        dut->eval();
    }
    return 0;
}

#ifdef DSC_MODULE_PROBES
int replay_error(const char* good, const char* bad, const char* input, const char* coverage) {
    const auto configs = replay_configs(good, bad);
    auto dut = std::make_unique<Design>();
    reset(*dut);
    const auto drives = dsc_test::error_drives(input);
    for (unsigned cycle = 0; cycle < drives.size(); ++cycle) {
        const auto& drive = drives[cycle];
        dut->clk = false;
        dut->cfg_valid = drive.config != 0;
        std::copy(configs[drive.config].begin(), configs[drive.config].end(), dut->cfg_payload.data());
        dut->pps_ready = drive.pps_ready;
        dut->start_valid = drive.start_valid;
        dut->pixel_valid = drive.pixel_valid;
        dut->pixel_data = drive.pixel;
        dut->out_ready = drive.out_ready;
        dut->chunk_ready = drive.chunk_ready;
        dut->eval();
        const auto& rtl = *dut->rootp;
        const auto errors = rtl.dsce_frame_top__DOT__core_error;
        const unsigned codes = rtl.dsce_frame_top__DOT__core_error_code;
        std::cout << cycle << ' ' << +dut->cfg_valid << ' ' << +dut->cfg_ready << ' '
                  << +rtl.dsce_frame_top__DOT__configured << ' ' << +rtl.dsce_frame_top__DOT__frame_active << ' '
                  << +dut->start_valid << ' ' << +dut->start_ready << ' ' << +dut->pps_ready << ' '
                  << +dut->pps_valid << ' ' << +dut->pixel_valid << ' ' << +dut->pixel_ready << ' '
                  << +dut->error_valid << ' ' << +dut->error_code << ' '
                  << +rtl.dsce_frame_top__DOT__cfg_fault << ' ' << +rtl.dsce_frame_top__DOT__geometry_fault << ' '
                  << +rtl.dsce_frame_top__DOT__output_fault << ' ' << +rtl.dsce_frame_top__DOT__controller_fault
                  << ' ' << (errors & 1) << ' ' << ((errors >> 1) & 1) << ' '
                  << (codes >> 8) << ' ' << (codes & 0xff) << ' '
                  << dsc_test::config_hash(rtl.dsce_frame_top__DOT__cfg.data(), true) << '\n';
        dut->clk = true;
        dut->eval();
    }
    save_coverage(*dut, coverage);
    return 0;
}
#endif

Results simulate(Design& dut, const std::array<std::uint32_t, 106>& config,
                 const std::vector<std::uint64_t>& input, const dsc_test::ReadySchedule& schedule, std::ostream& trace,
                 std::ostream& peripherals_trace, std::ostream& top_trace, std::ostream& slice_trace,
                 std::ostream& controller_trace, std::ofstream& admission_trace,
                 std::ofstream& normal_trace,
                 const char* probe_paths, const std::string& probe_output) {
    std::copy(config.begin(), config.end(), dut.cfg_payload.data());
    bool configured = false;
    std::optional<unsigned> start_accepted;
    Results got;
    std::optional<std::uint8_t> held_pps;
    std::optional<std::pair<std::uint32_t,std::uint8_t>> held_payload;
    std::optional<std::uint16_t> held_chunk;
    std::optional<ModuleProbes> probes;
    std::optional<PqrHistory> pqr_history;
    const auto probe_option = probe_paths ? std::string_view(probe_paths) : std::string_view{};
    const bool extended_history = probe_option == "--pqr-history-rich";
    const bool collect_history = extended_history || probe_option == "--pqr-history";
    for (unsigned cycle = 0; cycle < 500000; ++cycle) {
        dut.clk = false;
        dut.cfg_valid = !configured && (!schedule.start_probe || cycle >= schedule.start_probe->configure_at);
        dut.pps_ready = schedule.pps.ready(cycle);
        dut.start_valid = schedule.start_probe ? schedule.start_probe->start_valid(cycle, start_accepted)
                                              : configured && got.pps.size() == 128 && !start_accepted;
        dut.pixel_valid = start_accepted && got.pixels < input.size();
        dut.pixel_data = got.pixels < input.size() ? input[got.pixels] : std::uint64_t{0};
        dut.out_ready = schedule.payload.ready(cycle);
        dut.chunk_ready = schedule.chunk.ready(cycle);
        dut.eval();
        if (collect_history) {
            if (!pqr_history) pqr_history.emplace(probe_output, extended_history);
            pqr_history->sample(cycle);
        } else if (probe_paths) {
            if (!probes) probes.emplace(probe_paths, probe_output);
            probes->sample(cycle);
        }
        capture_scheduler(trace, dut, cycle);
        capture_peripherals(peripherals_trace, dut, cycle);
        capture_top(top_trace, dut, cycle);
        if (admission_trace.is_open())
            capture_admission(admission_trace, dut, cycle);
        capture_slices(slice_trace, dut, cycle);
#ifdef DSC_MODULE_PROBES
        capture_controller_inputs(controller_trace, dut, cycle);
        if (normal_trace.is_open()) capture_normal_frame(normal_trace, dut, cycle);
#else
        if (normal_trace.is_open()) throw std::runtime_error("normal probes require --module-probes");
#endif
        const auto pps = static_cast<std::uint8_t>(dut.pps_data);
        const auto payload = std::make_pair(static_cast<std::uint32_t>(dut.out_data),
                                            static_cast<std::uint8_t>(dut.out_keep));
        const auto chunk = static_cast<std::uint16_t>(dut.chunk_bytes);
        const bool pps_valid = static_cast<bool>(dut.pps_valid);
        const bool out_valid = static_cast<bool>(dut.out_valid);
        const bool chunk_valid = static_cast<bool>(dut.chunk_valid);
        if ((held_pps && (!pps_valid || *held_pps != pps)) ||
            (held_payload && (!out_valid || *held_payload != payload)) ||
            (held_chunk && (!chunk_valid || *held_chunk != chunk))) {
            throw std::runtime_error("output changed under backpressure at cycle " + std::to_string(cycle));
        }
        held_pps = pps_valid && !static_cast<bool>(dut.pps_ready) ? std::optional{pps} : std::nullopt;
        held_payload = out_valid && !static_cast<bool>(dut.out_ready) ? std::optional{payload} : std::nullopt;
        held_chunk = chunk_valid && !static_cast<bool>(dut.chunk_ready) ? std::optional{chunk} : std::nullopt;
        got.observe(static_cast<bool>(dut.cfg_ready));
        got.observe(static_cast<bool>(dut.start_ready));
        got.observe(static_cast<bool>(dut.pixel_ready));
        got.observe(static_cast<bool>(dut.pps_valid));
        if (static_cast<bool>(dut.pps_valid)) got.observe(static_cast<std::uint8_t>(dut.pps_data));
        got.observe(static_cast<bool>(dut.out_valid));
        if (static_cast<bool>(dut.out_valid)) {
            const auto keep = static_cast<std::uint8_t>(dut.out_keep);
            std::uint32_t mask = 0;
            for (unsigned lane = 0; lane < 4; ++lane) {
                if (keep & (1u << lane)) mask |= 0xffu << (8 * lane);
            }
            got.observe(keep);
            got.observe(static_cast<std::uint32_t>(dut.out_data) & mask);
        }
        got.observe(static_cast<bool>(dut.chunk_valid));
        if (static_cast<bool>(dut.chunk_valid)) got.observe(static_cast<std::uint16_t>(dut.chunk_bytes));
        got.observe(static_cast<bool>(dut.frame_done));
        if ((cycle + 1) % 5000 == 0)
            std::cerr << "progress cycle=" << (cycle + 1) << " pixels=" << got.pixels
                      << " bytes=" << got.bytes.size() << "\n";
        if (static_cast<bool>(dut.error_valid))
            throw std::runtime_error("RTL error_code " +
                  std::to_string(static_cast<std::uint32_t>(dut.error_code)) + " at cycle " + std::to_string(cycle));
        if (static_cast<bool>(dut.cfg_valid) && static_cast<bool>(dut.cfg_ready)) configured = true;
        if (static_cast<bool>(dut.pps_valid) && static_cast<bool>(dut.pps_ready)) {
            got.pps.push_back(static_cast<std::uint8_t>(dut.pps_data));
        }
        if (dut.start_valid && dut.start_ready && !start_accepted)
            start_accepted = cycle;
        if (static_cast<bool>(dut.pixel_valid) && static_cast<bool>(dut.pixel_ready)) ++got.pixels;
        if (static_cast<bool>(dut.out_valid) && static_cast<bool>(dut.out_ready)) {
            const auto word = static_cast<std::uint32_t>(dut.out_data);
            const auto keep = static_cast<std::uint8_t>(dut.out_keep);
            if (keep != 8 && keep != 12 && keep != 14 && keep != 15)
                throw std::runtime_error("illegal out_keep " + std::to_string(keep));
            for (int lane = 3; lane >= 0; --lane) {
                if (keep & (1u << lane)) got.bytes.push_back(word >> (8 * lane));
            }
        }
        if (static_cast<bool>(dut.chunk_valid) && static_cast<bool>(dut.chunk_ready))
            got.chunks.push_back(static_cast<std::uint16_t>(dut.chunk_bytes));
        const bool done = static_cast<bool>(dut.frame_done);
        dut.clk = true;
        dut.eval();
        if (done) {
            if (!configured || !start_accepted || got.pps.size()!=128 || got.pixels!=input.size())
                throw std::runtime_error("frame_done before all configured inputs were accepted");
            got.cycles = cycle + 1;
            return got;
        }
    }
    throw std::runtime_error("frame timed out: config=" + std::to_string(configured) +
            " pps=" + std::to_string(got.pps.size()) + " started=" + std::to_string(start_accepted.has_value()) +
            " pixels=" + std::to_string(got.pixels) + " output=" + std::to_string(got.bytes.size()));
}

template<typename T>
void write_bytes(const std::string& file, const std::vector<T>& bytes) {
    std::ofstream out(file, std::ios::binary);
    out.write(reinterpret_cast<const char*>(bytes.data()), bytes.size() * sizeof(T));
    if (!out) throw std::runtime_error("cannot write " + file);
}
}

int main(int argc, char** argv) {
    if (argc < 4 || argc > 6) {
        std::cerr << "Usage: fullframe <fixture-dir> <output-dir> <frames> [ready-schedule [probe-paths]]\n";
        return 2;
    }
    try {
        if (argc == 5 && std::string_view(argv[1]) == "frame-replay")
            return replay_frame(argv[2], argv[3], argv[4]);
        if (argc == 6 && std::string_view(argv[1]) == "admission-replay")
            return replay_admission(argv[2], argv[3], argv[4], argv[5]);
        if (argc == 6 && std::string_view(argv[1]) == "error-replay") {
#ifdef DSC_MODULE_PROBES
            return replay_error(argv[2], argv[3], argv[4], argv[5]);
#else
            throw std::runtime_error("error replay requires --module-probes");
#endif
        }
        const std::string fixtures = argv[1], out = argv[2];
        const auto schedule = argc >= 5 ? dsc_test::ReadySchedule::load(argv[4]) : dsc_test::ReadySchedule{};
        auto design = std::make_unique<Design>();
        for (int frame = 0; frame < std::stoi(argv[3]); ++frame) {
#if VM_COVERAGE
            design->contextp()->coveragep()->zero();
#endif
            // Every trace is an independent entry point for replay from reset.
            reset(*design);
            const auto index = std::to_string(frame);
            std::ifstream cfg(fixtures + "/cfg_" + index + ".hex");
            std::string config;
            if (!(cfg >> config)) throw std::runtime_error("cannot read config");
            std::ifstream pixels(fixtures + "/pixels_" + index + ".hex");
            std::vector<std::uint64_t> input;
            std::uint64_t pixel;
            while (pixels >> std::hex >> pixel) input.push_back(pixel);
            if (input.empty()) throw std::runtime_error("cannot read pixels");
            std::ofstream scheduler_trace(out + "/scheduler-" + index + ".tsv");
            std::ofstream peripheral_trace(out + "/peripherals-" + index + ".tsv");
            std::ofstream port_trace(out + "/top-ports-" + index + ".tsv");
            std::ofstream slice_trace(out + "/slice-registers-" + index + ".tsv");
            std::ofstream controller_trace(out + "/controller-inputs-" + index + ".tsv");
            if (!scheduler_trace || !peripheral_trace || !port_trace || !slice_trace || !controller_trace)
                throw std::runtime_error("cannot write trace");
            std::ofstream admission_trace;
            if (schedule.start_probe) {
                admission_trace.open(out + "/admission-" + index + ".tsv");
                if (!admission_trace) throw std::runtime_error("cannot open admission trace");
            }
            std::ofstream normal_trace;
            if (schedule.normal_probe) {
                normal_trace.open(out + "/normal-frame-" + index + ".tsv");
                if (!normal_trace) throw std::runtime_error("cannot open normal frame trace");
                dsc_test::NormalFrameTrace::header(normal_trace);
            }
            Results result = simulate(*design, hex_word<3392>(config), input, schedule,
                                      scheduler_trace, peripheral_trace, port_trace, slice_trace, controller_trace, admission_trace, normal_trace,
                                      argc == 6 ? argv[5] : nullptr, out + "/module-probes-" + index + ".tsv");
#if VM_COVERAGE
            design->contextp()->coveragep()->write((out + "/coverage-" + index + ".dat").c_str());
#endif
            write_bytes(out + "/pps-" + index + ".bin", result.pps);
            write_bytes(out + "/payload-" + index + ".bin", result.bytes);
            std::ofstream chunks(out + "/chunks-" + index + ".txt");
            for (auto length : result.chunks) chunks << length << '\n';
            std::cout << "frame=" << frame << " cycles=" << result.cycles
                      << " pixels=" << result.pixels << " pps=" << result.pps.size()
                      << " bytes=" << result.bytes.size() << " chunks=" << result.chunks.size()
                      << " port_trace=" << std::hex << result.port_trace << std::dec << '\n' << std::flush;
        }
    } catch (const std::exception& e) {
        std::cerr << e.what() << '\n';
        return 1;
    }
}
