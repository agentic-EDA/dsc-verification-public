#include "slice_kernels.hpp"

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

namespace {
template<class Streams> MuxQueues mux_queues(const Streams& streams) {
    return {&streams,
        [](const void* p, unsigned lane) {return static_cast<unsigned>((*static_cast<const Streams*>(p))[lane].bits.size());},
        [](const void* p, unsigned lane, unsigned idx) {return (*static_cast<const Streams*>(p))[lane].bits[idx];},
        [](const void* p, unsigned lane) {return static_cast<unsigned>((*static_cast<const Streams*>(p))[lane].lengths.size());},
        [](const void* p, unsigned lane) {return (*static_cast<const Streams*>(p))[lane].lengths.front();}};
}
}
MuxPorts Mux::observe(const MuxInputs& pin) const {
    MuxCState s{{}, held_word_, active_, accepted_, completed_, byte_count_, held_bits_,
                static_cast<int>(phase_), fault_};
    for (unsigned i = 0; i < 4; ++i) s.funnel[i] = streams_[i].funnel;
    const auto queues = mux_queues(streams_);
    const auto in = port_copy<MuxCIn>(pin);
    MuxCPorts out{};
    dsce_subc_mux_observe(&s, &in, &queues, &out);
    return port_copy<MuxPorts>(out);
}
void Mux::tick(const MuxInputs& pin) {
    MuxCState s{{}, held_word_, active_, accepted_, completed_, byte_count_, held_bits_,
                static_cast<int>(phase_), fault_};
    for (unsigned i = 0; i < 4; ++i) s.funnel[i] = streams_[i].funnel;
    const auto queues = mux_queues(streams_);
    using Streams = decltype(streams_);
    const MuxQueueWrites writes{&streams_,
        [](void* p, unsigned l) {
            auto& q = (*static_cast<Streams*>(p))[l];
            q.bits.clear(); q.lengths.clear();
        },
        [](void* p, unsigned l, bool v) {(*static_cast<Streams*>(p))[l].bits.push_back(v);},
        [](void* p, unsigned l) {(*static_cast<Streams*>(p))[l].bits.pop_front();},
        [](void* p, unsigned l, uint8_t v) {(*static_cast<Streams*>(p))[l].lengths.push_back(v);},
        [](void* p, unsigned l) {(*static_cast<Streams*>(p))[l].lengths.pop_front();}};
    const auto in = port_copy<MuxCIn>(pin);
    dsce_subc_mux_tick(&s, &in, &queues, &writes);
    for (unsigned i = 0; i < 4; ++i) streams_[i].funnel = s.funnel[i];
    held_word_ = s.held_word; active_ = s.active; accepted_ = s.accepted;
    completed_ = s.completed; byte_count_ = s.byte_count; held_bits_ = s.held_bits;
    phase_ = static_cast<Phase>(s.phase);
    fault_ = s.fault;
}

}
