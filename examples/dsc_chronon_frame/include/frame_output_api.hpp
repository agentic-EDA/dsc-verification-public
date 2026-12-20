#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace dsc {
struct FrameOutputInputs {
    bool rst_n{}, clear{}, begin_band{}, begin_bank{}, seal_band{}, seal_bank{}, out_ready{}, chunk_ready{};
    std::uint16_t frame_height{}, slice_height{}, begin_index{}, begin_y{};
    std::array<bool,2> write_valid{}, write_bank{}, write_half{}, chunk_write{};
    std::array<std::uint8_t,2> write_data{};
    std::array<std::uint16_t,2> chunk_index{}, chunk_size{};
};
struct FrameOutputPorts {
    std::array<bool,2> write_ready{}, band_ready{};
    bool out_valid{}, chunk_valid{}, band_done{}, band_done_bank{}, frame_done{}, fault{};
    std::uint32_t out_data{};
    std::uint8_t out_keep{};
    std::uint16_t chunk_bytes{};
};
struct FrameOutputObservation {
    bool active{};
    unsigned chunk_position{};
    unsigned chunk_length{};
    unsigned bank{}, row{}, column{}, y{};
    bool metadata_sent{};
};
class FrameOutput {
public:
    FrameOutput(unsigned max_height, unsigned max_chunk_bytes);
    FrameOutputPorts observe(const FrameOutputInputs&) const;
    FrameOutputObservation observe_serializer() const;
    void tick(const FrameOutputInputs&);
private:
    struct Slice {
        std::vector<std::uint8_t> bytes;
        std::vector<std::uint16_t> chunks;
        std::vector<bool> seen;
        unsigned written{}, chunk_count{}, chunk_sum{};
        bool fault{};
    };
    std::array<std::array<Slice,4>,2> banks_;
    unsigned max_height_, max_chunk_, capacity_;
    std::array<bool,2> ready_{};
    std::array<std::uint16_t,2> index_{}, y_{};
    bool read_bank_{}, controller_fault_{}, metadata_sent_{};
    unsigned next_index_{}, row_{}, column_{}, chunk_pos_{};
    std::array<unsigned,4> payload_pos_{};
};
}
