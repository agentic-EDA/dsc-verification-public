#pragma once
#include <array>
#include <cstdint>

namespace dsc {
std::array<std::uint32_t, 4> pixel_frontend(
    bool rgb, unsigned bpc, const std::array<std::uint16_t, 4>& pixels);
}
