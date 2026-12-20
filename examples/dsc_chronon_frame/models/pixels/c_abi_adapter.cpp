#include "pixel_buffer_api.hpp"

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

PixelBuffer::PixelBuffer(unsigned width) {
    for (auto& bank : banks_) bank.resize(width);
}
PixelBufferPorts PixelBuffer::observe(const PixelBufferInputs& ports) const {
    static_assert(sizeof(std::array<uint16_t,4>) == 4 * sizeof(uint16_t));
    const PixelCState state = {{full_[0], full_[1]}, write_bank_, read_bank_, fill_, written_rows_, line_idx_,
        static_cast<unsigned>(banks_[0].size())};
    const auto in = port_copy<PixelCIn>(ports);
    const uint16_t* banks[] = {banks_[0].empty() ? nullptr : banks_[0][0].data(),
                               banks_[1].empty() ? nullptr : banks_[1][0].data()};
    PixelCOut out{};
    dsce_subc_pixels_observe(&state, &in, banks, &out);
    return port_copy<PixelBufferPorts>(out);
}
void PixelBuffer::tick(const PixelBufferInputs& ports) {
    PixelCState state = {{full_[0], full_[1]}, write_bank_, read_bank_, fill_, written_rows_, line_idx_,
        static_cast<unsigned>(banks_[0].size())};
    const auto in = port_copy<PixelCIn>(ports);
    uint16_t* banks[] = {banks_[0].empty() ? nullptr : banks_[0][0].data(),
                         banks_[1].empty() ? nullptr : banks_[1][0].data()};
    dsce_subc_pixels_tick(&state, &in, banks);
    full_ = {state.full[0], state.full[1]};
    write_bank_ = state.write_bank;
    read_bank_ = state.read_bank;
    fill_ = state.fill;
    written_rows_ = state.written_rows;
    line_idx_ = state.line_idx;
}

}
