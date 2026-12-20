#include "slang_abi.h"
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

/* Local MSB-first bit writer over a 128-byte buffer. */
typedef struct {
    uint8_t *buf;
    int bit_count;
} bitwriter_t;

static void bw_put(bitwriter_t *bw, uint32_t val, int size)
{
    int i;
    for (i = size - 1; i >= 0; --i) {
        int bitcntmod8 = bw->bit_count % 8;
        int bufidx = bw->bit_count >> 3;
        int curbit = (int)((val >> i) & 1u);
        if (bitcntmod8 == 0) {
            bw->buf[bufidx] = 0;
        }
        if (curbit) {
            bw->buf[bufidx] = (uint8_t)(bw->buf[bufidx] | (1u << (7 - bitcntmod8)));
        }
        bw->bit_count++;
    }
}

/* Preserve low N bits of a possibly-signed 32-bit value. */
static uint32_t low_bits(int32_t v, int n)
{
    if (n >= 32) {
        return (uint32_t)v;
    }
    return ((uint32_t)v) & ((n == 32) ? 0xFFFFFFFFu : ((1u << n) - 1u));
}

void serialize_project_pps(const cfg_t* cfg, uint8_t* bytes)
{
    bitwriter_t bw;
    int i;

    if (bytes == 0) {
        return;
    }
    memset(bytes, 0, 128);
    bw.buf = bytes;
    bw.bit_count = 0;

    if (cfg == 0) {
        return;
    }

    /* dsc_version_major = 1 (4 bits) */
    bw_put(&bw, 0x1u, 4);
    /* dsc_version_minor = cfg->dsc_version_minor (4 bits) */
    bw_put(&bw, low_bits(cfg->dsc_version_minor, 4), 4);
    /* pps_identifier (8 bits) */
    bw_put(&bw, low_bits(cfg->pps_identifier, 8), 8);
    /* reserved 8 bits */
    bw_put(&bw, 0u, 8);
    /* bits_per_component (4 bits) */
    bw_put(&bw, low_bits(cfg->bits_per_component, 4), 4);
    /* linebuf_depth (4 bits) */
    bw_put(&bw, low_bits(cfg->linebuf_depth, 4), 4);
    /* reserved 2 bits */
    bw_put(&bw, 0u, 2);
    /* block_pred_enable (1) */
    bw_put(&bw, low_bits(cfg->block_pred_enable, 1), 1);
    /* convert_rgb (1) */
    bw_put(&bw, low_bits(cfg->convert_rgb, 1), 1);
    /* simple_422 (1) */
    bw_put(&bw, low_bits(cfg->simple_422, 1), 1);
    /* vbr_enable (1) */
    bw_put(&bw, low_bits(cfg->vbr_enable, 1), 1);
    /* bits_per_pixel (10) */
    bw_put(&bw, low_bits(cfg->bits_per_pixel, 10), 10);
    /* pic_height (16) */
    bw_put(&bw, low_bits(cfg->pic_height, 16), 16);
    /* pic_width (16) */
    bw_put(&bw, low_bits(cfg->pic_width, 16), 16);
    /* slice_height (16) */
    bw_put(&bw, low_bits(cfg->slice_height, 16), 16);
    /* slice_width (16) */
    bw_put(&bw, low_bits(cfg->slice_width, 16), 16);
    /* chunk_size (16) */
    bw_put(&bw, low_bits(cfg->chunk_size, 16), 16);
    /* reserved 6 bits */
    bw_put(&bw, 0u, 6);
    /* initial_xmit_delay (10) */
    bw_put(&bw, low_bits(cfg->initial_xmit_delay, 10), 10);
    /* initial_dec_delay (16) */
    bw_put(&bw, low_bits(cfg->initial_dec_delay, 16), 16);
    /* reserved 10 bits */
    bw_put(&bw, 0u, 10);
    /* initial_scale_value (6) */
    bw_put(&bw, low_bits(cfg->initial_scale_value, 6), 6);
    /* scale_increment_interval (16) */
    bw_put(&bw, low_bits(cfg->scale_increment_interval, 16), 16);
    /* reserved 4 bits */
    bw_put(&bw, 0u, 4);
    /* scale_decrement_interval (12) */
    bw_put(&bw, low_bits(cfg->scale_decrement_interval, 12), 12);
    /* reserved 11 bits */
    bw_put(&bw, 0u, 11);
    /* first_line_bpg_ofs (5) */
    bw_put(&bw, low_bits(cfg->first_line_bpg_ofs, 5), 5);
    /* nfl_bpg_offset (16) */
    bw_put(&bw, low_bits(cfg->nfl_bpg_offset, 16), 16);
    /* slice_bpg_offset (16) */
    bw_put(&bw, low_bits(cfg->slice_bpg_offset, 16), 16);
    /* initial_offset (16) */
    bw_put(&bw, low_bits(cfg->initial_offset, 16), 16);
    /* final_offset (16) */
    bw_put(&bw, low_bits(cfg->final_offset, 16), 16);
    /* reserved 3 bits */
    bw_put(&bw, 0u, 3);
    /* flatness_min_qp (5) */
    bw_put(&bw, low_bits(cfg->flatness_min_qp, 5), 5);
    /* reserved 3 bits */
    bw_put(&bw, 0u, 3);
    /* flatness_max_qp (5) */
    bw_put(&bw, low_bits(cfg->flatness_max_qp, 5), 5);

    /* RC parameter set */
    bw_put(&bw, low_bits(cfg->rc_model_size, 16), 16);
    bw_put(&bw, 0u, 4); /* reserved */
    bw_put(&bw, low_bits(cfg->rc_edge_factor, 4), 4);
    bw_put(&bw, 0u, 3); /* reserved */
    bw_put(&bw, low_bits(cfg->rc_quant_incr_limit0, 5), 5);
    bw_put(&bw, 0u, 3); /* reserved */
    bw_put(&bw, low_bits(cfg->rc_quant_incr_limit1, 5), 5);
    bw_put(&bw, low_bits(cfg->rc_tgt_offset_hi, 4), 4);
    bw_put(&bw, low_bits(cfg->rc_tgt_offset_lo, 4), 4);

    for (i = 0; i < 14; ++i) {
        bw_put(&bw, low_bits(cfg->rc_buf_thresh[i] >> 6, 8), 8);
    }
    for (i = 0; i < 15; ++i) {
        bw_put(&bw, low_bits(cfg->rc_range_parameters[i].range_min_qp, 5), 5);
        bw_put(&bw, low_bits(cfg->rc_range_parameters[i].range_max_qp, 5), 5);
        bw_put(&bw, low_bits(cfg->rc_range_parameters[i].range_bpg_offset, 6), 6);
    }

    /* DSC 1.2 extension bits. */
    if (cfg->dsc_version_minor == 2) {
        bw_put(&bw, 0u, 6); /* reserved */
        bw_put(&bw, low_bits(cfg->native_420, 1), 1);
        bw_put(&bw, low_bits(cfg->native_422, 1), 1);

        bw_put(&bw, 0u, 3); /* reserved (ignored) */
        bw_put(&bw, low_bits(cfg->second_line_bpg_ofs, 5), 5);

        bw_put(&bw, low_bits(cfg->nsl_bpg_offset, 16), 16);

        bw_put(&bw, low_bits(cfg->second_line_ofs_adj, 16), 16);
    }
}
