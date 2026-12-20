#pragma once
#include <array>
#include <cstdint>

namespace dsc {
enum class Encode { wait, begin, setup, run, seal, finished };
enum class CorePhase { idle, config, start, run };
struct FrameScheduleInputs {
    bool rst_n{}, start_accepted{}, frame_done{}, output_fault{};
    std::uint16_t frame_width{}, slice_width{}, frame_height{}, slice_height{};
    std::array<bool, 2> input_full{}, output_ready{}, core_cfg_ready{}, core_start_ready{},
        core_pixel_ready{}, core_done{}, core_chunk_valid{}, core_error{};
    std::array<std::uint16_t, 2> input_index{}, input_y{};
};
struct FrameScheduleOutputs {
    bool frame_active{}, fault{}, begin_band{}, seal_band{}, release_band{}, active_bank{}, half{};
    Encode encode{Encode::wait};
    std::uint16_t index{}, y{};
    std::array<CorePhase, 2> core{};
    std::array<bool, 2> cfg_valid{}, start_valid{}, read_valid{};
    std::array<std::uint16_t, 2> address{}, pixel_x{}, pixel_y{}, chunk_index{};
};
class FrameScheduler {
public:
    FrameScheduleOutputs observe(const FrameScheduleInputs&) const;
    void tick(const FrameScheduleInputs&);
private:
    FrameScheduleOutputs q_{};
    std::array<bool,2> complete_{};
    std::uint16_t next_index_{};
};
}
