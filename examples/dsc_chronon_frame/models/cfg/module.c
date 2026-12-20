#include "slang_abi.h"
#include "storage_abi.h"
#include <stdbool.h>
#include <stdint.h>
#include <string.h>

static bool within(int value, int minimum, int maximum) {
    return minimum <= value && value <= maximum;
}

static bool sampling_valid(const cfg_t *c) {
    const int flags[] = {
        c->native_420, c->native_422, c->simple_422, c->convert_rgb,
        c->vbr_enable, c->block_pred_enable, c->full_ich_err_precision
    };
    for (size_t i = 0; i < sizeof flags / sizeof flags[0]; ++i)
        if (flags[i] != 0 && flags[i] != 1) return false;

    int modes = c->native_420 + c->native_422 + c->simple_422;
    if (modes == 0) return true;
    if (modes > 1 || c->convert_rgb) return false;
    if ((c->pic_width | c->slice_width) & 1) return false;
    return !c->native_420 || ((c->pic_height | c->slice_height) & 1) == 0;
}

static bool rate_valid(const cfg_t *c) {
    if (!within(c->rc_model_size, 1, UINT16_MAX) || c->rcb_bits < 1) return false;
    if (!within(c->initial_offset, 0, c->rc_model_size - 1)) return false;
    if (!within(c->initial_xmit_delay, 0, 1023)) return false;
    // The 14 boundaries separate 15 intervals. Boundaries use 64-bit units.
    int previous = 0;
    for (int i = 0; i < 14; ++i) {
        int boundary = c->rc_buf_thresh[i];
        if (!within(boundary, previous, c->rc_model_size) || boundary % 64 != 0) return false;
        previous = boundary;
    }
    int last_qp = 2 * c->bits_per_component - 1;
    for (int i = 0; i < 15; ++i) {
        const range_cfg_t r = c->rc_range_parameters[i];
        if (!within(r.range_max_qp, 0, last_qp) ||
            !within(r.range_min_qp, 0, r.range_max_qp) ||
            !within(r.range_bpg_offset, -32, 31)) return false;
    }
    return true;
}

bool dsce_subc_cfg_legal(const cfg_t *c, int max_width, int max_height, int capacity) {
    if (!c || c->dsc_version_minor != 2) return false;
    const int depth = c->bits_per_component;
    if (!within(depth, 8, 16) || depth % 2 != 0 || !within(c->linebuf_depth, 8, 16)) return false;
    if (!within(c->bits_per_pixel, 96, 1023) || c->mux_word_size != (depth > 10 ? 64 : 48)) return false;
    const int dimensions[] = {c->pic_width, c->pic_height, c->slice_width, c->slice_height, c->chunk_size};
    for (size_t i = 0; i < sizeof dimensions / sizeof dimensions[0]; ++i)
        if (!within(dimensions[i], 1, UINT16_MAX)) return false;
    if (c->slice_width > max_width || c->slice_height > max_height) return false;
    if (!sampling_valid(c) || !rate_valid(c)) return false;

    const int divisor = c->native_420 || c->native_422 ? 2 : 1;
    const int64_t bits_x16 = (int64_t)(c->slice_width / divisor) * c->bits_per_pixel;
    return c->chunk_size == (bits_x16 + 127) / 128 &&
           (int64_t)c->slice_height * c->chunk_size <= capacity;
}

void dsce_subc_cfg_observe(const CfgCState *st, const CfgCIn *in, CfgCOut *out) {
    CfgCOut p = st->port;
    p.cfg_ready = in->allow_config && !st->port.pps_valid;
    p.pps_valid = st->port.pps_valid;
    p.configured = st->port.configured;
    p.fault = st->port.fault;
    p.cfg = st->port.cfg;
    if (st->port.pps_valid) {
        uint8_t byte = (st->position < 128u) ? st->pps[st->position] : (uint8_t)0;
        p.pps_data = byte;
    } else {
        p.pps_data = (uint8_t)0;
    }
    *out = p;
}

void dsce_subc_cfg_tick(CfgCState *st, const CfgCIn *in, int max_width, int max_height, int capacity) {
    bool cfg_ready = in->allow_config && !st->port.pps_valid;
    if (!in->rst_n) {
        memset(&st->port, 0, sizeof(st->port));
        memset(&st->port.cfg, 0, sizeof(st->port.cfg));
        memset(st->pps, 0, sizeof(st->pps));
        st->position = 0;
        return;
    }
    bool do_config = in->cfg_valid && cfg_ready;
    if (do_config) {
        bool ok = dsce_subc_cfg_legal(&in->payload, max_width, max_height, capacity);
        st->port.configured = ok;
        st->port.fault = !ok;
        if (ok) {
            st->port.cfg = in->payload;
            memset(st->pps, 0, sizeof(st->pps));
            serialize_project_pps(&st->port.cfg, st->pps);
            st->port.pps_valid = true;
            st->position = 0;
        }
    } else {
        if (st->port.pps_valid && in->pps_ready) {
            if (st->position == 127u) {
                st->port.pps_valid = false;
                st->position = 0;
            } else {
                st->position = st->position + 1u;
            }
        }
    }
}
