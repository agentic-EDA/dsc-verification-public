#include "frame_scheduler_api.hpp"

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

FrameScheduleOutputs FrameScheduler::observe(const FrameScheduleInputs& pin) const {
    const SchedCState state{port_copy<SchedCPorts>(q_), {complete_[0], complete_[1]}, next_index_};
    const auto input = port_copy<SchedCIn>(pin);
    SchedCPorts result{};
    dsce_subc_scheduler_observe(&state, &input, &result);
    return port_copy<FrameScheduleOutputs>(result);
}
void FrameScheduler::tick(const FrameScheduleInputs& pin) {
    SchedCState state{port_copy<SchedCPorts>(q_), {complete_[0], complete_[1]}, next_index_};
    const auto input = port_copy<SchedCIn>(pin);
    dsce_subc_scheduler_tick(&state, &input);
    q_ = port_copy<FrameScheduleOutputs>(state.q);
    complete_ = {state.complete[0], state.complete[1]};
    next_index_ = state.next_index;
}

}
