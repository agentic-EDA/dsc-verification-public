#pragma once
#include "Vdsce_frame_top.h"
#include "Vdsce_frame_top___024root.h"
#include "Vdsce_frame_top_dsce_top__MB18.h"
#include "slang_abi.h"
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>
#include <ostream>

inline void capture_scheduler(std::ostream& out, const Vdsce_frame_top& dut, unsigned cycle) {
    const auto& r = *dut.rootp;
    out << cycle << ' ' << unsigned(dut.rst_n) << ' ' << unsigned(r.dsce_frame_top__DOT__start)
        << ' ' << unsigned(dut.frame_done) << ' ' << unsigned(r.dsce_frame_top__DOT__output_fault)
        << ' ' << r.dsce_frame_top__DOT__internal_frame_width << ' ' << r.dsce_frame_top__DOT__internal_slice_width
        << ' ' << unsigned(r.dsce_frame_top__DOT__input_full)
        << ' ' << unsigned(r.dsce_frame_top__DOT__output_ready_banks)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_cfg_ready)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_start_ready)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_pixel_ready)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_done)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_chunk_valid)
        << ' ' << r.dsce_frame_top__DOT__input_index << ' ' << r.dsce_frame_top__DOT__input_y
        << ' ' << unsigned(r.dsce_frame_top__DOT__frame_active)
        << ' ' << unsigned(r.dsce_frame_top__DOT__controller_fault)
        << ' ' << unsigned(r.dsce_frame_top__DOT__encoder_phase)
        << ' ' << unsigned(r.dsce_frame_top__DOT__active_bank)
        << ' ' << unsigned(r.dsce_frame_top__DOT__half)
        << ' ' << r.dsce_frame_top__DOT__active_index << ' ' << r.dsce_frame_top__DOT__active_y
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_phase[0]) << ' ' << unsigned(r.dsce_frame_top__DOT__core_phase[1])
        << ' ' << unsigned(r.dsce_frame_top__DOT__read_valid)
        << ' ' << r.dsce_frame_top__DOT__read_address
        << ' ' << r.dsce_frame_top__DOT__core_pixel_x
        << ' ' << r.dsce_frame_top__DOT__core_pixel_y
        << ' ' << r.dsce_frame_top__DOT__core_chunk_index << '\n';
}

inline void capture_peripherals(std::ostream& out, const Vdsce_frame_top& dut, unsigned cycle) {
    const auto& r = *dut.rootp;
    out << cycle << ' ' << unsigned(dut.rst_n) << ' ' << unsigned(r.dsce_frame_top__DOT__start)
        << ' ' << unsigned(dut.pixel_valid) << ' ' << dut.pixel_data << ' ' << unsigned(dut.out_ready)
        << ' ' << unsigned(dut.chunk_ready) << ' ' << r.dsce_frame_top__DOT__internal_frame_width
        << ' ' << r.dsce_frame_top__DOT__internal_slice_width
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_cfg_ready)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_start_ready)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_pixel_ready)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_done)
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_out_valid)
        << ' ' << r.dsce_frame_top__DOT__core_out_data
        << ' ' << unsigned(r.dsce_frame_top__DOT__core_chunk_valid)
        << ' ' << r.dsce_frame_top__DOT__core_chunk_data
        << ' ' << unsigned(dut.pixel_ready)
        << ' ' << unsigned(dut.out_valid) << ' ' << unsigned(dut.out_keep) << ' ' << dut.out_data
        << ' ' << unsigned(dut.chunk_valid) << ' ' << dut.chunk_bytes
        << ' ' << unsigned(dut.frame_done) << ' ' << unsigned(dut.error_valid)
        << ' ' << unsigned(dut.cfg_valid) << ' ' << unsigned(dut.pps_ready)
        << ' ' << unsigned(dut.start_valid) << ' ' << unsigned(dut.cfg_ready)
        << ' ' << unsigned(dut.start_ready) << ' ' << unsigned(dut.pps_valid) << ' ' << unsigned(dut.pps_data) << '\n';
}

inline void capture_top(std::ostream& out, const Vdsce_frame_top& dut, unsigned cycle) {
    out << cycle << ' ' << +dut.cfg_valid << ' ' << +dut.pps_ready << ' ' << +dut.start_valid
        << ' ' << +dut.pixel_valid << ' ' << dut.pixel_data << ' ' << +dut.out_ready
        << ' ' << +dut.chunk_ready << ' ' << +dut.cfg_ready << ' ' << +dut.start_ready
        << ' ' << +dut.pixel_ready << ' ' << +dut.pps_valid << ' ' << +dut.pps_data
        << ' ' << +dut.out_valid << ' ' << +dut.out_keep << ' ' << dut.out_data
        << ' ' << +dut.chunk_valid << ' ' << dut.chunk_bytes << ' ' << +dut.frame_done
        << ' ' << +dut.error_valid << ' ' << +dut.error_code;
    for (unsigned lane = 0; lane < 2; ++lane) {
        const unsigned shift = 16 * (1 - lane);
        out << ' ' << ((dut.recon_valid >> lane) & 1)
            << ' ' << ((dut.recon_x >> shift) & 0xffff)
            << ' ' << ((dut.recon_y >> shift) & 0xffff);
        for (unsigned component = 0; component < 4; ++component)
            out << ' ' << dut.recon_data[7 - lane*4 - component];
        out << ' ' << static_cast<std::uint32_t>(dut.peak_core_output_bytes >> (32 * (1 - lane)));
    }
    out << '\n';
}

inline void capture_admission(std::ostream& out, const Vdsce_frame_top& dut, unsigned cycle,
                              bool include_error_code = false) {
    const auto& r = *dut.rootp;
    out << cycle << ' ' << +dut.cfg_valid << ' ' << +dut.cfg_ready
        << ' ' << +r.dsce_frame_top__DOT__configured
        << ' ' << +r.dsce_frame_top__DOT__frame_active
        << ' ' << +dut.start_valid << ' ' << +dut.start_ready << ' ' << +dut.pps_valid
        << ' ' << +dut.error_valid << ' ' << +dut.pixel_ready;
    if (include_error_code) out << ' ' << +dut.pps_ready << ' ' << +dut.error_code;
    out << '\n';
}

#ifdef DSC_MODULE_PROBES
#define DSC_CORE_SIGNAL(name) name
#else
#define DSC_CORE_SIGNAL(name) __PVT__##name
#endif

inline void capture_slices(std::ostream& out, const Vdsce_frame_top& dut, unsigned cycle) {
    const auto& top = *dut.rootp;
    const Vdsce_frame_top_dsce_top__MB18* const cores[]{
        top.__PVT__dsce_frame_top__DOT__encoders__BRA__0__KET____DOT__u_core,
        top.__PVT__dsce_frame_top__DOT__encoders__BRA__1__KET____DOT__u_core,
    };
    for (unsigned idx = 0; idx < 2; ++idx) {
        const auto& core = *cores[idx];
        const auto bit = [idx](unsigned value) { return (value >> idx) & 1u; };
        const unsigned packed_lane = 1 - idx;
        std::array<std::uint32_t,996> words;
        static_assert(sizeof(words) == sizeof(work_t), "Slang ABI differs from elaborated work width");
        std::reverse_copy(core.DSC_CORE_SIGNAL(work_q).data(), core.DSC_CORE_SIGNAL(work_q).data()+words.size(), words.begin());
        work_t work{};
        std::memcpy(&work, words.data(), sizeof(work));
        out << cycle << ' ' << idx << ' ' << +core.DSC_CORE_SIGNAL(phase) << ' ' << core.DSC_CORE_SIGNAL(group_base)
            << ' ' << core.DSC_CORE_SIGNAL(row) << ' ' << +core.DSC_CORE_SIGNAL(sample_index) << ' ' << work.s.groupCount
            << ' ' << work.s.primaryQp << ' ' << work.s.prevQp << ' ' << work.s.bufferFullness
            << ' ' << work.s.numBits << ' ' << work.s.chunkCount << ' ' << work.s.stQp << ' '
            << work.s.ichSelected << ' ' << work.s.errorOccurred
            << ' ' << bit(top.dsce_frame_top__DOT__core_cfg_ready)
            << ' ' << bit(top.dsce_frame_top__DOT__core_start_ready)
            << ' ' << bit(top.dsce_frame_top__DOT__core_pixel_ready)
            << ' ' << bit(top.dsce_frame_top__DOT__core_done)
            << ' ' << bit(top.dsce_frame_top__DOT__core_out_valid)
            << ' ' << ((top.dsce_frame_top__DOT__core_out_data >> (8 * packed_lane)) & 0xff)
            << ' ' << bit(top.dsce_frame_top__DOT__core_chunk_valid)
            << ' ' << ((top.dsce_frame_top__DOT__core_chunk_data >> (16 * packed_lane)) & 0xffff)
            << ' ' << core.DSC_CORE_SIGNAL(mux_bytes) << ' ' << +core.error_code << '\n';
    }
}

#ifdef DSC_MODULE_PROBES
inline void capture_controller_inputs(std::ostream& out, const Vdsce_frame_top& dut, unsigned cycle) {
    const auto& top = *dut.rootp;
    const Vdsce_frame_top_dsce_top__MB18* const cores[]{
        top.__PVT__dsce_frame_top__DOT__encoders__BRA__0__KET____DOT__u_core,
        top.__PVT__dsce_frame_top__DOT__encoders__BRA__1__KET____DOT__u_core,
    };
    for (unsigned index = 0; index < 2; ++index) {
        const auto& core = *cores[index];
        out << cycle << ' ' << index << ' ' << +core.u_control__DOT__start
            << ' ' << +core.u_control__DOT__line_full << ' ' << +core.u_control__DOT__prediction_valid
            << ' ' << +core.u_control__DOT__mux_push_ready << ' ' << +core.u_control__DOT__mux_drained
            << ' ' << +core.u_control__DOT__drain_complete << ' ' << +core.u_control__DOT__output_drained
            << ' ' << +core.u_control__DOT__fault << '\n';
    }
}
#endif

#undef DSC_CORE_SIGNAL
