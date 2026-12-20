#include "frame_output_api.hpp"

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

FrameOutput::FrameOutput(unsigned height, unsigned chunk)
    : max_height_(height), max_chunk_(chunk), capacity_(height * chunk) {
    for (auto& bank : banks_)
        for (auto& slot : bank) {
            slot.bytes.resize(capacity_);
            slot.chunks.resize(max_height_);
            slot.seen.resize(max_height_);
        }
}
FrameOutputPorts FrameOutput::observe(const FrameOutputInputs& pin) const {

    FrameOutCState state{};
    state.max_height = max_height_; state.max_chunk = max_chunk_; state.capacity = capacity_;
    for (unsigned b = 0; b < 2; ++b) {
        state.ready[b] = ready_[b]; state.index[b] = index_[b]; state.y[b] = y_[b];
        for (unsigned c = 0; c < 4; ++c) {
            const auto& slot = banks_[b][c];
            state.banks[b][c] = {slot.bytes.data(), slot.chunks.data(), {&slot.seen, get_flag},
                                  slot.written, slot.chunk_count, slot.chunk_sum, slot.fault};
        }
    }
    state.read_bank = read_bank_; state.controller_fault = controller_fault_;
    state.metadata_sent = metadata_sent_; state.next_index = next_index_;
    state.row = row_; state.column = column_; state.chunk_pos = chunk_pos_;
    for (unsigned i = 0; i < 4; ++i) state.payload_pos[i] = payload_pos_[i];
    const auto in = port_copy<FrameOutCIn>(pin);

    FrameOutCPorts out{};
    dsce_subc_frame_output_observe(&state, &in, &out);
    return port_copy<FrameOutputPorts>(out);
}
FrameOutputObservation FrameOutput::observe_serializer() const {
    const bool active = ready_[read_bank_] && index_[read_bank_] == next_index_;
    if (!active) return {};
    return {true, chunk_pos_, banks_[read_bank_].at(column_).chunks.at(row_),
            read_bank_, row_, column_, y_[read_bank_], metadata_sent_};
}

void FrameOutput::tick(const FrameOutputInputs& pin) {

    FrameOutCState state{};
    state.max_height = max_height_; state.max_chunk = max_chunk_; state.capacity = capacity_;
    for (unsigned b = 0; b < 2; ++b) {
        state.ready[b] = ready_[b]; state.index[b] = index_[b]; state.y[b] = y_[b];
        for (unsigned c = 0; c < 4; ++c) {
            const auto& slot = banks_[b][c];
            state.banks[b][c] = {slot.bytes.data(), slot.chunks.data(), {&slot.seen, get_flag},
                                  slot.written, slot.chunk_count, slot.chunk_sum, slot.fault};
        }
    }
    state.read_bank = read_bank_; state.controller_fault = controller_fault_;
    state.metadata_sent = metadata_sent_; state.next_index = next_index_;
    state.row = row_; state.column = column_; state.chunk_pos = chunk_pos_;
    for (unsigned i = 0; i < 4; ++i) state.payload_pos[i] = payload_pos_[i];
    const auto in = port_copy<FrameOutCIn>(pin);

    FrameOutSlotWrite bank_writes[2][4];
    for (unsigned b = 0; b < 2; ++b)
        for (unsigned c = 0; c < 4; ++c) {
            auto& slot = banks_[b][c];
            bank_writes[b][c] = {slot.bytes.data(), slot.chunks.data(), {&slot.seen, set_flag}};
        }
    dsce_subc_frame_output_tick(&state, &in, bank_writes);
    for (unsigned b = 0; b < 2; ++b) {
        ready_[b] = state.ready[b]; index_[b] = state.index[b]; y_[b] = state.y[b];
        for (unsigned c = 0; c < 4; ++c) {
            auto& slot = banks_[b][c];
            const auto& output = state.banks[b][c];
            slot.written = output.written; slot.chunk_count = output.chunk_count;
            slot.chunk_sum = output.chunk_sum; slot.fault = output.fault;
        }
    }
    read_bank_ = state.read_bank; controller_fault_ = state.controller_fault;
    metadata_sent_ = state.metadata_sent; next_index_ = state.next_index;
    row_ = state.row; column_ = state.column; chunk_pos_ = state.chunk_pos;
    for (unsigned i = 0; i < 4; ++i) payload_pos_[i] = state.payload_pos[i];
}

}
