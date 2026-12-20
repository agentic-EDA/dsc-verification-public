#pragma once

#include "normal_frame_probe.hpp"

#ifdef DSC_MODULE_PROBES
#include <cstddef>

inline void capture_normal_frame(std::ostream& out, const Vdsce_frame_top& dut, unsigned cycle) {
    const auto& r = *dut.rootp;
#define FRAME(name) r.dsce_frame_top__DOT__##name
#define BAND(name) FRAME(u_input__DOT__##name)
#define OUTPUT(name) FRAME(u_output__DOT__##name)
    const bool active = OUTPUT(active);
    const unsigned bank = OUTPUT(read_bank);
    const auto word16 = [](unsigned packed, unsigned index) { return (packed >> ((1 - index) * 16)) & 0xffffu; };
    dsc_test::NormalFrameTrace row{
        cycle, FRAME(internal_frame_width), FRAME(internal_slice_width), FRAME(u_frame_cfg__DOT__byte_index),
        FRAME(frame_active), FRAME(half), OUTPUT(begin_band), FRAME(active_bank), FRAME(active_y),
        BAND(write_bank), BAND(write_address), BAND(x), BAND(rows_written), BAND(row_in_band),
        BAND(next_band), BAND(band_full), BAND(release_valid), BAND(release_bank), active,
        active ? bank : 0u, active ? unsigned(OUTPUT(read_row)) : 0u,
        active ? unsigned(OUTPUT(read_column)) : 0u, active ? word16(OUTPUT(bank_y),bank) : 0u,
        active ? unsigned(OUTPUT(chunk_position)) : 0u, active ? unsigned(OUTPUT(chunk_bytes)) : 0u,
        active && OUTPUT(metadata_sent), OUTPUT(band_done), OUTPUT(band_done_bank),
    };
    constexpr auto cfg_words = sizeof(cfg_t) / sizeof(std::uint32_t);
    constexpr auto word_of = [](std::size_t field) { return cfg_words - 1 - field / sizeof(std::uint32_t); };
    for (unsigned n = 0; n < row.lanes.size(); ++n) {
        const auto slot = (1 - n) * 2;
        const auto& data = BAND(read_data);
        const auto& cfg = FRAME(core_cfg)[n];
        row.lanes[n] = {word16(BAND(band_index), n), word16(BAND(band_y), n), FRAME(core_phase)[n],
                        word16(FRAME(core_pixel_y), n), (BAND(read_valid) >> n) & 1u,
                        (BAND(read_bank) >> n) & 1u, word16(BAND(read_address), n),
                        (std::uint64_t(data[slot + 1]) << 32) | data[slot],
                        static_cast<std::int32_t>(cfg[word_of(offsetof(cfg_t, xstart))]),
                        static_cast<std::int32_t>(cfg[word_of(offsetof(cfg_t, ystart))]),
                        (dut.recon_valid >> n) & 1u, word16(FRAME(core_recon_x), n), word16(FRAME(core_recon_y), n)};
    }
    row.write(out);
#undef OUTPUT
#undef BAND
#undef FRAME
}
#endif
