#pragma once
#include "slang_abi.h"
#include <array>
#include <cstdint>

namespace dsc {
struct CoreRequest {
    bool rst_n{}, cfg_valid{}, start{}, pixel_valid{}, out_ready{}, chunk_ready{true}, pps_ready{true};
    cfg_t config{};
    std::uint64_t pixel{};
};
struct CoreResponse {
    bool config_ready{}, start_ready{}, pixel_ready{}, done{}, error{}, out_valid{}, chunk_valid{};
    std::uint8_t out_data{};
    std::uint16_t chunk_bytes{};
    std::uint8_t error_code{};
    bool recon_valid{};
    std::uint16_t recon_x{}, recon_y{};
    std::array<std::uint32_t,4> recon{};
    std::uint32_t peak{};
};
}
