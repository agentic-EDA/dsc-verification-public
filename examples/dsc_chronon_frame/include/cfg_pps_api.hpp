#pragma once
#include "slang_abi.h"
#include <array>
#include <cstdint>

extern "C" void serialize_project_pps(const cfg_t*, std::uint8_t*);

namespace dsc {
struct CfgPpsInputs {
    bool rst_n{}, allow_config{}, cfg_valid{}, pps_ready{};
    cfg_t payload{};
};
struct CfgPpsPorts {
    bool cfg_ready{}, configured{}, fault{}, pps_valid{};
    std::uint8_t pps_data{};
    cfg_t cfg{};
};
class CfgPps {
public:
    CfgPps(int max_width, int max_height, int capacity)
        : max_width_(max_width), max_height_(max_height), capacity_(capacity) {}
    CfgPpsPorts observe(const CfgPpsInputs&) const;
    void tick(const CfgPpsInputs&);
    unsigned byte_index() const { return position_; }
private:
    bool legal(const cfg_t&) const;
    int max_width_, max_height_, capacity_;
    CfgPpsPorts state_{};
    std::array<std::uint8_t,128> pps_{};
    unsigned position_{};
};
}
