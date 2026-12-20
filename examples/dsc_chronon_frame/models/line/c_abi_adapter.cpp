#include "line_buffer_api.hpp"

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
bool get_flag(const void* context, unsigned i) {
    return (*static_cast<const std::vector<bool>*>(context))[i];
}
void set_flag(void* context, unsigned i, bool value) {
    (*static_cast<std::vector<bool>*>(context))[i] = value;
}
}

LineBuffer::LineBuffer(unsigned width) : current_(width + 3), current_valid_(width + 3) {
    for (auto& row : previous_) row.resize(width);
    for (auto& row : pending_) row.resize(width);
}
LineBufferOutputs LineBuffer::observe(const LineBufferInputs& pin) const {
    static_assert(sizeof(FourSamples) == 8);
    const LineCState state{{previous_valid_[0], previous_valid_[1], previous_valid_[2],
                            previous_valid_[3], previous_valid_[4]}, row_,
                           static_cast<unsigned>(current_.size()), static_cast<unsigned>(previous_[0].size())};
    const auto input = port_copy<LineCIn>(pin);
    const uint16_t* previous[5];
    for (unsigned i = 0; i < 5; ++i) previous[i] = previous_[i].data();
    LineCPorts result{};
    dsce_subc_line_observe(&state, &input, current_.data(), {&current_valid_, get_flag}, previous, &result);
    return port_copy<LineBufferOutputs>(result);
}
void LineBuffer::tick(const LineBufferInputs& pin) {
    LineCState state{{previous_valid_[0], previous_valid_[1], previous_valid_[2],
                      previous_valid_[3], previous_valid_[4]}, row_,
                     static_cast<unsigned>(current_.size()), static_cast<unsigned>(previous_[0].size())};
    const auto input = port_copy<LineCIn>(pin);
    uint16_t* previous[5];
    uint16_t* pending[5];
    for (unsigned i = 0; i < 5; ++i) {
        previous[i] = previous_[i].data();
        pending[i] = pending_[i].data();
    }
    dsce_subc_line_tick(&state, &input, current_.data(), {&current_valid_, set_flag}, previous, pending);
    for (unsigned i = 0; i < 5; ++i) previous_valid_[i] = state.previous_valid[i];
    row_ = state.row;
}

}
