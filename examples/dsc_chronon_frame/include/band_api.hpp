#pragma once
#include <array>
#include <cstdint>
#include <vector>

namespace dsc {
struct BandInputs {
    bool rst_n{}, clear{}, in_valid{}, release_valid{}, release_bank{};
    std::uint16_t frame_width{}, frame_height{}, band_height{};
    std::uint64_t in_data{};
    std::array<bool, 2> read_valid{}, read_bank{};
    std::array<std::uint16_t, 2> read_address{};
};
struct BandOutputs {
    bool in_ready{};
    std::array<bool, 2> full{};
    std::array<std::uint16_t, 2> index{}, y{};
    std::array<std::uint64_t, 2> read_data{};
};
struct BandObservation {
    unsigned write_bank{}, address{}, column{}, row{}, band_row{}, next_band{};
};
class BandInput {
public:
    BandInput(unsigned max_width, unsigned max_band_height);
    BandOutputs observe(const BandInputs&) const;
    void tick(const BandInputs&);
    BandObservation observation() const {
        return {write_bank_, address_, column_, row_, band_row_, band_index_};
    }
private:
    std::array<std::vector<std::uint64_t>, 2> data_;
    std::array<bool, 2> full_{};
    std::array<std::uint16_t, 2> index_{}, y_{};
    unsigned write_bank_{}, address_{}, column_{}, row_{}, band_row_{}, band_index_{}, band_y_{};
};
}
