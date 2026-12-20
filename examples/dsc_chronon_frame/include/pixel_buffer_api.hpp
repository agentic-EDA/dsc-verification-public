#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace dsc {
struct PixelBufferInputs {
    bool rst_n{}, clear{}, release{}, in_valid{};
    std::uint16_t line_width{}, slice_height{};
    std::array<std::uint32_t,4> samples{};
    std::int32_t read_base{};
};
struct PixelBufferPorts {
    bool in_ready{}, line_full{};
    std::uint16_t line_index{};
    std::array<std::array<std::uint32_t,32>,4> window{};
};
class PixelBuffer {
public:
    explicit PixelBuffer(unsigned max_width);
    PixelBufferPorts observe(const PixelBufferInputs&) const;
    void tick(const PixelBufferInputs&);
private:
    std::array<std::vector<std::array<std::uint16_t,4>>,2> banks_;
    std::array<bool,2> full_{};
    unsigned write_bank_{}, read_bank_{}, fill_{};
    std::uint16_t written_rows_{}, line_idx_{};
};
}
