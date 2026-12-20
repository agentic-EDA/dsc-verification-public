#pragma once
#include "slang_abi.h"
#include <array>
#include <cstdint>
#include <vector>

namespace dsc {
struct LineBufferInputs {
    bool rst_n{}, clear{}, commit{}, advance{};
    const cfg_t* cfg{};
    unsigned commit_base{}, commit_count{};
    int read_base{}, bp_base{};
    std::array<std::array<std::uint32_t,4>,3> commit_samples{};
};
struct LineBufferOutputs {
    std::array<std::array<std::uint32_t,32>,4> current{};
    std::array<std::array<std::uint32_t,32>,5> previous{}, block_prediction{};
};
class LineBuffer {
public:
    explicit LineBuffer(unsigned max_width);
    LineBufferOutputs observe(const LineBufferInputs&) const;
    void tick(const LineBufferInputs&);
private:
    using FourSamples = std::array<std::uint16_t,4>;
    std::vector<FourSamples> current_;
    std::vector<bool> current_valid_;
    std::array<std::vector<std::uint16_t>,5> previous_, pending_;
    std::array<bool,5> previous_valid_{};
    unsigned row_{};
};
}
