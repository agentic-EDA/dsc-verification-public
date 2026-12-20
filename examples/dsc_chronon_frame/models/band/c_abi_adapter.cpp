#include "band_api.hpp"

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

BandInput::BandInput(unsigned width, unsigned height) {
    for (auto& bank : data_) bank.resize(static_cast<std::size_t>(width) * height);
}
BandOutputs BandInput::observe(const BandInputs& ports) const {
    const BandCState state = {{full_[0], full_[1]}, {index_[0], index_[1]}, {y_[0], y_[1]},
        write_bank_, address_, column_, row_, band_row_, band_index_, band_y_,
        static_cast<unsigned>(data_[0].size())};
    const auto in = port_copy<BandCIn>(ports);
    const uint64_t* memory[] = {data_[0].data(), data_[1].data()};
    BandCOut out{};
    dsce_subc_band_observe(&state, &in, memory, &out);
    return port_copy<BandOutputs>(out);
}
void BandInput::tick(const BandInputs& ports) {
    BandCState state = {{full_[0], full_[1]}, {index_[0], index_[1]}, {y_[0], y_[1]},
        write_bank_, address_, column_, row_, band_row_, band_index_, band_y_,
        static_cast<unsigned>(data_[0].size())};
    const auto in = port_copy<BandCIn>(ports);
    uint64_t* memory[] = {data_[0].data(), data_[1].data()};
    dsce_subc_band_tick(&state, &in, memory);
    full_ = {state.full[0], state.full[1]};
    index_ = {state.index[0], state.index[1]};
    y_ = {state.y[0], state.y[1]};
    write_bank_ = state.write_bank;
    address_ = state.address;
    column_ = state.column;
    row_ = state.row;
    band_row_ = state.band_row;
    band_index_ = state.band_index;
    band_y_ = state.band_y;
}

}
