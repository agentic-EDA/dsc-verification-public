#include "pixel_frontend_api.hpp"
extern "C" void dsce_pixel_frontend_subc(bool, unsigned, const uint16_t*, uint32_t*);
namespace dsc {
std::array<std::uint32_t, 4> pixel_frontend(
    bool rgb, unsigned bpc, const std::array<std::uint16_t, 4>& pixels)
{
    std::array<std::uint32_t, 4> result{};
    dsce_pixel_frontend_subc(rgb, bpc, pixels.data(), result.data());
    return result;
}
}
