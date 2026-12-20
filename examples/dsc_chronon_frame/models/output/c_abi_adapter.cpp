#include "output_buffer_api.hpp"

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

OutputBuffer::OutputBuffer(unsigned capacity, unsigned height)
    : bytes_(capacity ? capacity : 1), sizes_(height ? height : 1), metadata_(sizes_.size()) {}
OutputBufferPorts OutputBuffer::observe(const OutputBufferInputs& pin) const {
    const OutCState s{write_, read_, length_, chunk_read_, peak_, chunks_, sealed_, fault_,
                     static_cast<unsigned>(bytes_.size()), static_cast<unsigned>(sizes_.size())};
    const auto input = port_copy<OutCIn>(pin);
    OutCPorts ports{};
    dsce_subc_output_observe(&s, &input, bytes_.data(), sizes_.data(), {&metadata_, get_flag}, &ports);
    return port_copy<OutputBufferPorts>(ports);
}
void OutputBuffer::tick(const OutputBufferInputs& pin) {
    OutCState s{write_, read_, length_, chunk_read_, peak_, chunks_, sealed_, fault_,
                static_cast<unsigned>(bytes_.size()), static_cast<unsigned>(sizes_.size())};
    const auto input = port_copy<OutCIn>(pin);
    dsce_subc_output_tick(&s, &input, bytes_.data(), sizes_.data(), {&metadata_, get_flag}, {&metadata_, set_flag});
    write_ = s.write; read_ = s.read; length_ = s.length; chunk_read_ = s.chunk_read;
    peak_ = s.peak; chunks_ = s.chunks; sealed_ = s.sealed; fault_ = s.fault;
}

}
