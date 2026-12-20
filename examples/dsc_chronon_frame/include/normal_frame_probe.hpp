#pragma once

#include <array>
#include <cstdint>
#include <ostream>

namespace dsc_test {

struct NormalLaneTrace {
    unsigned band_index{}, band_y{}, phase{}, pixel_y{}, read_valid{}, read_bank{}, read_address{};
    std::uint64_t read_data{};
    int cfg_x{}, cfg_y{};
    unsigned recon_valid{}, local_x{}, local_y{};
};

struct NormalFrameTrace {
    unsigned cycle{}, frame_width{}, slice_width{}, pps_index{}, frame_active{}, half{};
    unsigned begin_band{}, active_bank{}, active_y{};
    unsigned write_bank{}, address{}, x{}, row{}, band_row{}, next_band{}, full{};
    unsigned release_valid{}, release_bank{};
    unsigned output_active{}, output_bank{}, output_row{}, output_column{}, output_y{};
    unsigned chunk_pos{}, chunk_length{}, metadata_sent{}, band_done{}, band_done_bank{};
    std::array<NormalLaneTrace, 2> lanes{};

    static void header(std::ostream& out) {
        out << "cycle frame_width slice_width pps_index frame_active half begin_band active_bank active_y"
               " write_bank address x row band_row next_band full release_valid release_bank"
               " output_active output_bank output_row output_column output_y"
               " chunk_pos chunk_length metadata_sent band_done band_done_bank";
        for (unsigned n = 0; n < 2; ++n)
            for (const char* field : {"band_index", "band_y", "phase", "pixel_y", "read_valid", "read_bank",
                                      "read_address", "read_data", "cfg_x", "cfg_y", "recon_valid", "local_x", "local_y"})
                out << ' ' << field << n;
        out << '\n';
    }

    void write(std::ostream& out) const {
        out << cycle << ' ' << frame_width << ' ' << slice_width << ' ' << pps_index
            << ' ' << frame_active << ' ' << half << ' ' << begin_band << ' ' << active_bank
            << ' ' << active_y << ' ' << write_bank << ' ' << address << ' ' << x << ' ' << row
            << ' ' << band_row << ' ' << next_band << ' ' << full << ' ' << release_valid
            << ' ' << release_bank << ' ' << output_active << ' ' << output_bank << ' ' << output_row
            << ' ' << output_column << ' ' << output_y << ' ' << chunk_pos << ' ' << chunk_length
            << ' ' << metadata_sent << ' ' << band_done << ' ' << band_done_bank;
        for (const auto& lane : lanes)
            out << ' ' << lane.band_index << ' ' << lane.band_y << ' ' << lane.phase << ' ' << lane.pixel_y
                << ' ' << lane.read_valid << ' ' << lane.read_bank << ' ' << lane.read_address
                << ' ' << lane.read_data << ' ' << lane.cfg_x << ' ' << lane.cfg_y
                << ' ' << lane.recon_valid << ' ' << lane.local_x << ' ' << lane.local_y;
        out << '\n';
    }
};

} // namespace dsc_test
