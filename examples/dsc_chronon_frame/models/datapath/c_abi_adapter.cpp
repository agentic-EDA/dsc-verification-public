#include "slice_kernels.hpp"

#include <cstring>
#include <stdexcept>
#include <utility>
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
// The existing C candidate uses free callback functions. Scope each invocation
// to its owning slice and selected entropy instances, including on worker threads.
struct Dispatch {
    Activity* initialize{};
    Activity* first_symbol{};
    Activity* decision{};
    std::array<Activity*, 3> symbols{};
};
thread_local const Dispatch* dispatch;

class BindDispatch {
public:
    explicit BindDispatch(const Dispatch& bindings) : previous_(std::exchange(dispatch, &bindings)) {}
    ~BindDispatch() { dispatch = previous_; }
    BindDispatch(const BindDispatch&) = delete;
    BindDispatch& operator=(const BindDispatch&) = delete;
private:
    const Dispatch* previous_;
};
}

extern "C" void dsc_datapath_entropy(bool enable, bool start, bool ich, const cfg_t* cfg,
                                    const work_t* work, DscEntropyC* out) {
    if (!dispatch) throw std::logic_error("DSC entropy has no owning slice");
    Activity* unit = nullptr;
    if (start) unit = dispatch->initialize;
    else if (work->unit_index == 0) unit = dispatch->first_symbol;
    else unit = dispatch->symbols.at(work->unit_index - 1);
    if (!unit) throw std::logic_error("DSC entropy instance is not bound");
    *out = port_copy<DscEntropyC>(unit->invoke(entropy, enable, start, ich, *cfg, *work));
}
extern "C" bool dsc_datapath_choose(const cfg_t* cfg, const work_t* work) {
    if (!dispatch || !dispatch->decision) throw std::logic_error("DSC mode selector is not bound");
    return dispatch->decision->invoke(choose_mode, *cfg, *work);
}
state_t initialize_slice_state(const cfg_t& cfg) {
    state_t out{};
    dsce_subc_datapath_init(&cfg, &out);
    return out;
}
work_t prepare_group(const cfg_t& cfg, const work_t& work, const window_t& win, int x, int y) {
    work_t out{};
    dsce_subc_datapath_prepare(&cfg, &work, &win, x, y, &out);
    return out;
}
Entropy encode_group_start(const cfg_t& cfg, const work_t& work, int x,
                           Activity& initialize, Activity& first_symbol, Activity& decision) {
    const Dispatch bindings{&initialize, &first_symbol, &decision, {}};
    const BindDispatch bound(bindings);
    DscEntropyC out{};
    dsce_subc_datapath_start(&cfg, &work, x, &out);
    return port_copy<Entropy>(out);
}
Entropy encode_group_remaining(const cfg_t& cfg, const work_t& work, const Code& code,
                               const std::array<Activity*, 3>& symbols) {
    const Dispatch bindings{nullptr, nullptr, nullptr, symbols};
    const BindDispatch bound(bindings);
    DscEntropyC out{};
    const auto in = port_copy<DscCodeC>(code);
    dsce_subc_datapath_remaining(&cfg, &work, &in, &out);
    return port_copy<Entropy>(out);
}
Sample return_pixel(const cfg_t& cfg, Sample pixels) {
    dsce_subc_datapath_pixel(&cfg, pixels.data());
    return pixels;
}

}
