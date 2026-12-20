#pragma once

#include "band_api.hpp"
#include "cfg_pps_api.hpp"
#include "core_bus.hpp"
#include "frame_output_api.hpp"
#include "frame_scheduler_api.hpp"
#include "module_binding.hpp"

namespace dsc {

struct FrameInputs {
    bool rst_n{}, cfg_valid{}, pps_ready{}, start_valid{}, pixel_valid{}, out_ready{}, chunk_ready{};
    std::uint16_t frame_width{}, slice_width{}, frame_height{}, slice_height{};
    std::uint64_t pixel{};
    cfg_t config{};
    std::array<CoreResponse, 2> core{};
};

struct FramePorts {
    BandOutputs band{};
    FrameOutputPorts output{};
    FrameScheduleOutputs schedule{};
    bool pixel_ready{};
    bool cfg_ready{}, pps_valid{}, start_ready{}, error{};
    std::uint8_t pps_data{};
    std::uint8_t error_code{};
    std::array<CoreRequest, 2> requests{};
    std::array<CoreResponse, 2> slice_ports{};
    std::array<std::uint32_t,2> peak{};
    FrameOutputObservation serializer{};
    bool configured{};
    std::array<bool, 6> fault_sources{};
    cfg_t retained_config{};
    BandObservation band_state{};
    unsigned pps_index{}, internal_frame_width{}, internal_slice_width{};
};

// Child bindings come from dsce_frame_top, u_input and u_output in generated/structure.json.
// CoreResponse is the boundary at either encoders[i].u_core instance.
class FramePeripherals {
public:
    FramePeripherals(unsigned max_frame_width, unsigned max_band_height, unsigned max_chunk_bytes,
                     ModuleBinding<CfgPps> config, ModuleBinding<BandInput> input,
                     ModuleBinding<FrameOutput> output)
        : max_frame_width_(max_frame_width), max_band_height_(max_band_height),
          max_chunk_bytes_(max_chunk_bytes), config_(config), input_(input), output_(output) {}

    FramePorts advance(const FrameInputs& pins);

private:
    bool geometry_legal(const cfg_t&) const;
    unsigned max_frame_width_, max_band_height_, max_chunk_bytes_;
    bool geometry_fault_{};
    ModuleBinding<CfgPps> config_;
    ModuleBinding<BandInput> input_;
    ModuleBinding<FrameOutput> output_;
    FrameScheduler scheduler_;
    std::array<std::uint32_t,2> peak_{};
};
}
