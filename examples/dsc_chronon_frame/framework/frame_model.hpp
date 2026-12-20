#pragma once
#include "bindings.hpp"

#include <array>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace dsc_chronon {
class FrameModel {
public:
    static constexpr std::uint64_t phase_batch = 512;
    static constexpr std::uint64_t max_edges = 500001; // Includes the initial reset.

    explicit FrameModel(const std::filesystem::path& yaml) {
        register_units();
        run_ = chronon::SimulationBuilder().buildFromYAML(yaml.string());
        if (run_.units_created != instances.size() || run_.connections_made != slice_names.size() * 4)
            throw std::runtime_error("Chronon assembly does not match the DSC elaboration");
        bind_models(run_.unit_map);
        frame_ = &unit<FrameUnit>(run_.unit_map, frame_name);
    }

    void encode(FrameStimulus& stimulus) {
        frame_->stimulus = &stimulus;
        run_.simulation->initialize();
        while (!frame_->done && ticks_ < 2 * max_edges) {
            const auto batch = std::min(phase_batch, 2 * max_edges - ticks_);
            if (run_.simulation->run(batch) != batch)
                throw std::runtime_error("Chronon stopped during a DSC hardware phase");
            ticks_ += batch;
        }
        run_.simulation->finalize();
        if (!frame_->done)
            throw std::runtime_error("DSC encoder did not complete before the cycle limit");
        for (std::size_t i = 0; i < slice_names.size(); ++i) {
            if (slice_commits(i) != hardware_edges() || controller_commits(i) != hardware_edges())
                throw std::runtime_error("DSC instances disagreed on the number of active edges");
        }
    }

    void write_activity(const std::filesystem::path& activity_output) const {
        std::ofstream file(activity_output);
        if (!file) throw std::runtime_error("cannot record DSC instance activity");
        file << "{\n";
        for (std::size_t i = 0; i < instances.size(); ++i) {
            const auto& instance = instances[i];
            const auto calls = unit<HardwareUnit>(run_.unit_map, instance.runtime_name).activity.calls;
            file << "  \"" << instance.rtl_path << "\": " << calls
                 << (i + 1 == instances.size() ? "\n" : ",\n");
        }
        file << "}\n";
        if (!file) throw std::runtime_error("failed to write instance activity");
    }

    std::uint64_t hardware_edges() const { return frame_->activity.calls; }
    std::uint64_t scheduler_ticks() const { return ticks_; }
    std::uint64_t parallel_batches() const { return run_.simulation->epochFreeRunCount(); }
    std::size_t native_units() const { return run_.units_created; }
    std::size_t native_channels() const { return run_.connections_made; }
    std::uint64_t slice_commits(unsigned lane) const {
        return unit<HardwareUnit>(run_.unit_map, slice_names.at(lane)).activity.calls;
    }
    std::uint64_t controller_commits(unsigned lane) const {
        return unit<HardwareUnit>(run_.unit_map, controller_names.at(lane)).activity.calls;
    }

private:
    chronon::SimulationBuilder::Result run_;
    FrameUnit* frame_{};
    std::uint64_t ticks_{};
};
}
