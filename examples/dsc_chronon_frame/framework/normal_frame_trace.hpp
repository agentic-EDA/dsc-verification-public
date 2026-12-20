#pragma once

#include "chronon_units.hpp"
#include "normal_frame_probe.hpp"

namespace dsc_chronon {

inline void capture_normal_frame(std::ostream& out, unsigned cycle, const dsc::FramePorts& ports,
                                 const std::array<SliceObservation, 2>& slices) {
    const auto& sched = ports.schedule;
    const auto& band = ports.band_state;
    const auto& ser = ports.serializer;
    dsc_test::NormalFrameTrace row{
        cycle, ports.internal_frame_width, ports.internal_slice_width, ports.pps_index, sched.frame_active,
        sched.half, sched.begin_band, sched.active_bank, sched.y, band.write_bank, band.address,
        band.column, band.row, band.band_row, band.next_band,
        unsigned(ports.band.full[0]) | (unsigned(ports.band.full[1]) << 1),
        sched.release_band, sched.active_bank, ser.active, ser.bank, ser.row, ser.column, ser.y,
        ser.chunk_position, ser.chunk_length, ser.metadata_sent, ports.output.band_done, ports.output.band_done_bank,
    };
    for (unsigned n = 0; n < slices.size(); ++n) {
        const auto& pin = slices[n].pins;
        const auto& cfg = ports.requests[n].config;
        row.lanes[n] = {ports.band.index[n], ports.band.y[n], unsigned(sched.core[n]), sched.pixel_y[n],
                        sched.read_valid[n], sched.active_bank, sched.address[n], ports.band.read_data[n],
                        cfg.xstart, cfg.ystart, pin.recon_valid, pin.recon_x, pin.recon_y};
    }
    row.write(out);
}

} // namespace dsc_chronon
