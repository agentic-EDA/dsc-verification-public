#pragma once
#include "slang_abi.h"
#include "module_binding.hpp"
#include <array>
#include <cstdint>
#include <deque>
#include <vector>

namespace dsc {
using Sample = std::array<std::uint32_t,4>;
using Samples = std::array<Sample,3>;
using Lanes = std::array<std::uint32_t,4>;
using Wide = unsigned __int128;
struct Code {
    std::array<Wide,4> bits{};
    Lanes length{};
};
struct Entropy {
    work_t work{};
    Code code{};
};
work_t ich(bool enabled, bool query, const cfg_t&, const work_t&);
bool choose_mode(const cfg_t&, const work_t&);
work_t commit_mode(const work_t&);
Entropy entropy(bool enabled, bool initialize, bool ich_preferred, const cfg_t&, const work_t&);
work_t rate_control(unsigned operation, const cfg_t&, const work_t&);

class BlockPrediction {
public:
    explicit BlockPrediction(unsigned max_width)
        : decisions_((max_width + 2)/3), valid_(decisions_.size()) {}
    std::uint8_t prediction(unsigned group) const;
    bool valid(unsigned group) const;
    work_t tick(bool rst_n, bool clear, bool clear_line, bool enable, const cfg_t&, const work_t&);
private:
    std::vector<std::uint8_t> decisions_;
    std::vector<bool> valid_;
};

struct MuxInputs {
    const cfg_t* config{};
    bool rst_n{}, clear{}, push_valid{}, flush{}, out_ready{};
    Lanes max_size{};
    Lanes push_length{};
    std::array<std::uint64_t,4> push_bits{};
};
struct MuxPorts {
    bool push_ready{}, drained{}, quiescent{}, out_valid{}, fault{};
    std::uint64_t word{};
    std::uint8_t bytes{};
    std::uint32_t byte_count{}, completed{};
};
class Mux {
public:
    MuxPorts observe(const MuxInputs&) const;
    void tick(const MuxInputs&);
private:
    struct Stream {
        std::deque<bool> bits;
        std::deque<std::uint8_t> lengths;
        unsigned funnel{};
    };
    enum class Phase { wait, check, send };
    std::array<Stream,4> streams_{};
    std::uint64_t held_word_{};
    unsigned active_{}, accepted_{}, completed_{}, byte_count_{}, held_bits_{};
    Phase phase_{Phase::wait};
    bool fault_{};
};

state_t initialize_slice_state(const cfg_t&);
work_t prepare_group(const cfg_t&, const work_t& saved, const window_t&, int x, int y);
Entropy encode_group_start(const cfg_t&, const work_t&, int group_x,
                           Activity& initialize, Activity& first_symbol, Activity& decision);
Entropy encode_group_remaining(const cfg_t&, const work_t&, const Code&,
                               const std::array<Activity*, 3>& symbols);
Sample return_pixel(const cfg_t&, Sample);
}
