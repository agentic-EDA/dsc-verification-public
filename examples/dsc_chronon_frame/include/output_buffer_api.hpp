#pragma once
#include <cstdint>
#include <vector>

namespace dsc {
struct OutputBufferInputs {
    bool rst_n{}, clear{}, in_valid{}, write_chunk{}, seal{}, vbr{}, out_ready{}, chunk_ready{};
    std::uint64_t in_data{};
    std::uint32_t seal_bytes{};
    std::uint16_t chunk_index{}, chunk_size{}, seal_chunks{}, cbr_chunk_size{};
    std::uint8_t in_bytes{};
};
struct OutputBufferPorts {
    bool in_ready{}, out_valid{}, chunk_valid{}, drained{}, fault{};
    std::uint32_t written_bytes{}, high_watermark{};
    std::uint16_t chunk_data{};
    std::uint8_t out_data{};
};
class OutputBuffer {
public:
    OutputBuffer(unsigned capacity, unsigned max_height);
    OutputBufferPorts observe(const OutputBufferInputs&) const;
    void tick(const OutputBufferInputs&);
private:
    std::vector<std::uint8_t> bytes_;
    std::vector<std::uint16_t> sizes_;
    std::vector<bool> metadata_;
    std::uint32_t write_{}, read_{}, length_{}, chunk_read_{}, peak_{};
    std::uint16_t chunks_{};
    bool sealed_{}, fault_{};
};
}
