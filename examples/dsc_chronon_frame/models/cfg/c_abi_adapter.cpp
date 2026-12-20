#include "cfg_pps_api.hpp"

#include <cstring>
#include <type_traits>
template<class To, class From> To port_copy(const From& v) {
    static_assert(sizeof(To) == sizeof(From));
    static_assert(alignof(To) == alignof(From));
    static_assert(std::is_trivially_copyable_v<From> && std::is_trivially_copyable_v<To>);
    To out{};
    std::memcpy(&out, &v, sizeof(out));
    return out;
}
extern "C" {
#include "storage_abi.h"
}
namespace dsc {

bool CfgPps::legal(const cfg_t& c) const {
    return dsce_subc_cfg_legal(&c, max_width_, max_height_, capacity_);
}
CfgPpsPorts CfgPps::observe(const CfgPpsInputs& ports) const {
    CfgCState state = {port_copy<CfgCOut>(state_), {}, position_};
    std::memcpy(state.pps, pps_.data(), sizeof(state.pps));
    const auto in = port_copy<CfgCIn>(ports);
    CfgCOut out{};
    dsce_subc_cfg_observe(&state, &in, &out);
    return port_copy<CfgPpsPorts>(out);
}
void CfgPps::tick(const CfgPpsInputs& ports) {
    CfgCState state = {port_copy<CfgCOut>(state_), {}, position_};
    std::memcpy(state.pps, pps_.data(), sizeof(state.pps));
    const auto in = port_copy<CfgCIn>(ports);
    dsce_subc_cfg_tick(&state, &in, max_width_, max_height_, capacity_);
    state_ = port_copy<CfgPpsPorts>(state.port);
    std::memcpy(pps_.data(), state.pps, sizeof(state.pps));
    position_ = state.position;
}

}
