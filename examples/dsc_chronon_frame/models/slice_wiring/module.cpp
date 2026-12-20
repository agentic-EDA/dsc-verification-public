#include "slice.hpp"
#include "flatness_api.h"
#include "pixel_frontend_api.hpp"

#include <algorithm>
#include <array>
#include <cstdint>
#include <cstring>

extern "C" void dsce_pred_quant_recon_active(const cfg_t*, const work_t*, work_t*);

namespace dsc {
namespace {
enum Phase {
    idle=0, load=1, group_init=2, predict=4, vlc_init=8, vlc_unit=9, commit=12, rate=14,
    next_line=18, flush_wait=20, vbr_drain=21, finalize=22, output_data=23, complete=24, fault=25
};

unsigned internal_width(const cfg_t& c) {
    return c.slice_width >> (c.native_422 != 0 || c.native_420 != 0);
}

bool flush(unsigned phase) {
    return phase == flush_wait || phase == vbr_drain || phase == finalize
        || phase == output_data || phase == complete;
}

OutputBufferInputs output_defaults(const cfg_t& cfg) {
    OutputBufferInputs ports{};
    ports.vbr = cfg.vbr_enable != 0;
    ports.cbr_chunk_size = cfg.chunk_size;
    return ports;
}

std::array<std::uint16_t,4> extract_lanes(std::uint64_t packed) {
    std::array<std::uint16_t,4> lanes{};
    for (unsigned i = 0; i < lanes.size(); ++i)
        lanes[i] = static_cast<std::uint16_t>(packed >> (16 * (3 - i)));
    return lanes;
}
}

unsigned Slice::bytes_generated() const {
    const auto cfg = config_->observe({}).cfg;
    MuxInputs in{};
    in.config = &cfg;
    return mux_->observe(in).byte_count;
}

CoreResponse Slice::observe() const {
    CfgPpsInputs config_in{};
    config_in.allow_config = position_.phase == idle;
    const auto config_out = config_->observe(config_in);
    const auto& cfg = config_out.cfg;
    const auto& phase = position_.phase;
    PixelBufferInputs pixel_in{};
    pixel_in.line_width = internal_width(cfg);
    pixel_in.slice_height = cfg.slice_height;
    const auto pixel = pixels_->observe(pixel_in);
    const auto buffer = output_->observe(output_defaults(cfg));
    MuxInputs mux_in{};
    mux_in.config = &cfg;
    const auto mux = mux_->observe(mux_in);
    CoreResponse ports{};
    ports.config_ready = config_out.cfg_ready;
    ports.start_ready = phase == idle && config_out.configured && !config_out.pps_valid && !config_out.fault;
    ports.pixel_ready = phase != idle && phase != complete && phase != fault && pixel.in_ready;
    ports.done = phase == complete;
    ports.error = config_out.fault || mux.fault || buffer.fault || work_.s.errorOccurred != 0 || phase == fault;
    ports.error_code = config_out.fault ? 1 : mux.fault ? 2 : buffer.fault ? 3 : ports.error ? 4 : 0;
    ports.out_valid = buffer.out_valid;
    ports.out_data = buffer.out_data;
    ports.chunk_valid = buffer.chunk_valid;
    ports.chunk_bytes = buffer.chunk_data;
    ports.peak = buffer.high_watermark;
    if (recon_count_) {
        ports.recon_valid = true;
        ports.recon_x = recon_base_ + recon_index_;
        ports.recon_y = recon_row_;
        ports.recon = return_pixel(cfg, recon_[recon_index_]);
    }
    return ports;
}

reference::Inputs Slice::tick(const CoreRequest& request) {
    const auto port = observe();
    const auto phase = static_cast<unsigned>(position_.phase);
    const auto x = static_cast<int>(position_.group_base);
    const auto y = static_cast<int>(position_.row);
    const auto sample_index = static_cast<unsigned>(position_.sample_index);
    const auto cfg_in = CfgPpsInputs{request.rst_n, phase == idle, request.cfg_valid,
                                    request.pps_ready, request.config};
    const auto config = config_->observe(cfg_in);
    const auto& cfg = config.cfg;
    const auto width = internal_width(cfg);
    const bool start = request.start && port.start_ready;
    const bool bp_clear = phase == next_line && y + 1 < cfg.slice_height;
    const bool predict_valid = bp_->valid(x / 3);
    const bool sample_last = sample_index == 2 || x + sample_index + 1 == width;
    const bool drain_complete = work_.s.chunkCount >= cfg.slice_height - 1;

    PixelBufferInputs pixel_in{};
    pixel_in.rst_n = request.rst_n;
    pixel_in.clear = start;
    pixel_in.release = phase == next_line;
    pixel_in.line_width = width;
    pixel_in.slice_height = cfg.slice_height;
    pixel_in.in_valid = request.pixel_valid && port.pixel_ready;
    pixel_in.read_base = x;
    if (pixel_in.in_valid) {
        const auto components = extract_lanes(request.pixel);
        pixel_in.samples = kernels_.frontend.invoke(pixel_frontend, cfg.convert_rgb, cfg.bits_per_component, components);
    }
    const auto pixel_out = pixels_->observe(pixel_in);

    LineBufferInputs line_in{};
    line_in.rst_n = request.rst_n;
    line_in.clear = start;
    line_in.cfg = &cfg;
    line_in.commit = phase == commit;
    line_in.commit_base = x;
    line_in.commit_count = work_.valid_samples;
    line_in.advance = phase == next_line;
    line_in.read_base = x;
    line_in.bp_base = bp_x_ / 3 * 3;

    auto mux_in = MuxInputs{};
    mux_in.config = &cfg;
    mux_in.rst_n = request.rst_n;
    mux_in.clear = start;
    mux_in.flush = flush(phase);
    mux_in.push_valid = phase == vlc_unit;
    std::copy_n(work_.s.maxSeSize, 4, mux_in.max_size.begin());
    Entropy coded{};
    if (mux_in.push_valid) {
        coded = encode_group_remaining(cfg, work_, code_, kernels_.entropy_remaining);
        mux_in.push_length = coded.code.length;
        for (unsigned i = 0; i < mux_in.push_bits.size(); ++i)
            mux_in.push_bits[i] = static_cast<std::uint64_t>(coded.code.bits[i]);
    }
    const auto mux_out = mux_->observe(mux_in);

    auto out = output_defaults(cfg);
    out.rst_n = request.rst_n;
    out.clear = start;
    out.in_data = mux_out.word;
    out.in_bytes = mux_out.bytes;
    out.in_valid = mux_out.out_valid;
    out.out_ready = request.out_ready;
    out.chunk_ready = request.chunk_ready;
    out.seal = phase == finalize;
    out.seal_chunks = cfg.slice_height;
    out.seal_bytes = out.vbr ? std::max(static_cast<int>(mux_out.byte_count), chunk_sum_)
                             : cfg.chunk_size * cfg.slice_height;
    auto next_work = work_;
    auto next_code = code_;
    if (!request.rst_n) {
        next_work = {};
        next_code = {};
        chunk_sum_ = 0;
    } else if (start) {
        next_work = {};
        next_work.s = initialize_slice_state(cfg);
        next_code = {};
        chunk_sum_ = 0;
    } else {
        switch (phase) {
        case group_init:
            if (y == 0 || predict_valid) {
                const auto lines = lines_->observe(line_in);
                window_t window{};
                std::memcpy(window.orig, pixel_out.window.data(), sizeof(window.orig));
                std::memcpy(window.curr, lines.current.data(), sizeof(window.curr));
                std::memcpy(window.prev, lines.previous.data(), sizeof(window.prev));
                window.pred_sel = bp_->prediction(x / 3);
                next_work = kernels_.history.invoke(ich, true, false, cfg, prepare_group(cfg, work_, window, x, y));
            }
            break;
        case predict: {
            work_t predicted = work_;
            kernels_.pqr.invoke(dsce_pred_quant_recon_active, &cfg, &work_, &predicted);
            work_t flattened;
            kernels_.flat.invoke(flatness_step, sample_last, &cfg, &predicted, &flattened);
            next_work = kernels_.ich.invoke(ich, true, true, cfg, flattened);
            if (!sample_last) {
                next_work.x = work_.x + 1;
                next_work.sample_index = work_.sample_index + 1;
            }
            break;
        }
        case vlc_init: {
            const auto first = encode_group_start(cfg, work_, x, kernels_.entropy_init,
                                                  kernels_.entropy_zero, kernels_.decision);
            next_work = first.work;
            next_code = first.code;
            break;
        }
        case vlc_unit:
            if (mux_out.push_ready) next_work = coded.work;
            break;
        case commit: {
            const auto committed = kernels_.mode.invoke(commit_mode, work_);
            for (unsigned i = 0; i < line_in.commit_samples.size(); ++i)
                for (unsigned lane = 0; lane < line_in.commit_samples[i].size(); ++lane)
                    line_in.commit_samples[i][lane] = committed.m.curr[lane][16 + i];
            next_work = kernels_.offset.invoke(rate_control, 0, cfg, committed);
            next_work.s.groupCount = work_.s.groupCount + 1;
            break;
        }
        case rate:
        case vbr_drain:
            if (phase == rate || !drain_complete) {
                next_work = kernels_.rate.invoke(rate_control, phase == rate ? 1 : 2, cfg, work_);
                if (next_work.s.chunkCount > work_.s.chunkCount) {
                    out.write_chunk = out.vbr;
                    out.chunk_index = work_.s.chunkCount;
                    out.chunk_size = next_work.s.last_chunk_size;
                }
            }
            if (phase == rate) {
                std::memset(next_work.s.quantizedResidual, 0, sizeof(next_work.s.quantizedResidual));
                std::memset(next_work.s.quantizedResidualMid, 0, sizeof(next_work.s.quantizedResidualMid));
                std::memset(next_work.s.midpointSelected, 0, sizeof(next_work.s.midpointSelected));
            }
            break;
        case next_line:
            next_work.s.groupCountLine = 0;
            break;
        case finalize:
            if (out.vbr) {
                out.write_chunk = true;
                out.chunk_index = cfg.slice_height - 1;
                out.chunk_size = std::max(0, static_cast<int>(mux_out.byte_count) - chunk_sum_);
            }
            if (work_.s.bufferFullness > (cfg.initial_xmit_delay * cfg.bits_per_pixel >> 4) ||
                (out.vbr && work_.s.chunkCount > cfg.slice_height - 1))
                next_work.s.errorOccurred = 1;
            break;
        }
    }
    const auto output_state = output_->observe(out);
    mux_in.out_ready = output_state.in_ready;

    work_t bp_request{};
    if (bp_active_) {
        bp_request.s = bp_state_;
        bp_request.x = bp_x_;
        bp_request.base = bp_x_ / 3 * 3;
        const auto lines = lines_->observe(line_in);
        std::memcpy(bp_request.m.prev, lines.block_prediction.data(), sizeof(bp_request.m.prev));
    }
    const auto bp_result = bp_->tick(request.rst_n, start, bp_clear, bp_active_, cfg, bp_request);
    if (!request.rst_n || start) {
        bp_state_ = next_work.s;
        bp_active_ = false;
        bp_x_ = 0;
        recon_count_ = recon_index_ = 0;
    } else {
        if (bp_clear) {
            bp_active_ = true;
            bp_x_ = 0;
        } else if (bp_active_) {
            bp_state_ = bp_result.s;
            if (bp_x_ + 1 == width) bp_active_ = false;
            else ++bp_x_;
        }
        if (recon_count_) { --recon_count_; ++recon_index_; }
        if (phase == commit) {
            recon_ = line_in.commit_samples;
            recon_count_ = work_.valid_samples;
            recon_index_ = 0;
            recon_base_ = x;
            recon_row_ = y;
        }
        if (out.write_chunk && phase != finalize && out.chunk_index < cfg.slice_height - 1)
            chunk_sum_ += out.chunk_size;
    }

    reference::Inputs ctl{};
    ctl.rst_n = request.rst_n;
    ctl.start = start;
    ctl.line_full = pixel_out.line_full;
    ctl.prediction_valid = predict_valid;
    ctl.mux_push_ready = mux_out.push_ready;
    ctl.mux_drained = mux_out.drained;
    ctl.drain_complete = drain_complete;
    ctl.output_drained = output_state.drained && !config.pps_valid;
    ctl.fault = port.error;
    ctl.width = cfg.slice_width;
    ctl.height = cfg.slice_height;
    ctl.native_420 = cfg.native_420;
    ctl.native_422 = cfg.native_422;
    ctl.vbr_enable = cfg.vbr_enable;
    config_->tick(cfg_in);
    lines_->tick(line_in);
    pixels_->tick(pixel_in);
    mux_->tick(mux_in);
    output_->tick(out);
    work_ = next_work;
    code_ = next_code;
    return ctl;
}
}
