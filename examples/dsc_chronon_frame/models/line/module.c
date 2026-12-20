/* DSC line buffer model - pure C11 translation unit.
 *
 * Mirrors the Slang AST / C++ reference implementation of dsce_line_buffer.
 * Caller owns all memory; all instance state is held in LineCState and the
 * caller-provided storage (current/previous/pending arrays and valid flags).
 */

#include "slang_abi.h"
#include "storage_abi.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <string.h>

/* Local helpers (not exported). */

static int lb_sample_depth(const cfg_t *c, unsigned channel) {
    int d = (int)c->bits_per_component;
    if (c->convert_rgb && c->bits_per_component != 16 && (channel == 1u || channel == 2u))
        d += 1;
    return d;
}

static int lb_imin_int(int a, int b) { return (a < b) ? a : b; }

static int lb_clampi(int v, int lo, int hi) {
    if (hi < lo) hi = lo;
    if (v > hi) return hi;
    if (v < lo) return lo;
    return v;
}

/* linebank_sample: quantize `value` (at `depth` bits) to linebuf_depth bits
 * then widen back, with round-to-nearest and clamping, matching the AST. */
static uint16_t lb_linebank_sample(const cfg_t *c, int depth, int value) {
    int shift = depth - (int)c->linebuf_depth;
    if (shift < 0) shift = 0;
    int rounding = (shift == 0) ? 0 : (1 << (shift - 1));
    int shifted = (value + rounding) >> shift;
    int maximum = (1 << c->linebuf_depth) - 1;
    if (shifted > maximum) shifted = maximum;
    if (shifted < 0) shifted = 0;
    return (uint16_t)(shifted << shift);
}

static int lb_width(const cfg_t *c) {
    int shift = (c->native_420 || c->native_422) ? 1 : 0;
    return c->slice_width >> shift;
}

void dsce_subc_line_observe(const LineCState *state, const LineCIn *in,
                           const void *current, FlagReader current_valid,
                           const uint16_t *const previous[5], LineCPorts *out) {
    const cfg_t *c = in->cfg;
    const uint16_t (*samp)[4] = (const uint16_t (*)[4])current;

    /* Zero outputs first. */
    for (unsigned ch = 0; ch < 4u; ch++)
        for (unsigned i = 0; i < 32u; i++) out->current[ch][i] = 0u;
    for (unsigned b = 0; b < 5u; b++)
        for (unsigned i = 0; i < 32u; i++) {
            out->previous[b][i] = 0u;
            out->block_prediction[b][i] = 0u;
        }

    const int width = lb_width(c);
    const int high = (width > 0) ? (width - 1) : 0;

    /* Current window. */
    for (unsigned ch = 0; ch < 4u; ch++) {
        int d = lb_sample_depth(c, ch);
        uint32_t midpoint = (d > 0) ? (uint32_t)1u << (d - 1) : 0u;
        for (int i = 0; i < 32; i++) {
            int address = in->read_base - 16 + i;
            uint32_t value = midpoint;
            if (address >= 0) {
                unsigned ua = (unsigned)address;
                if (ua < state->capacity && current_valid.get(current_valid.context, ua))
                    value = (uint32_t)samp[ua][ch];
            }
            out->current[ch][i] = value;
        }
    }

    /* Previous / block-prediction windows. */
    for (unsigned c5 = 0; c5 < 5u; c5++) {
        int sample_d = (c5 < 4u) ? lb_sample_depth(c, c5) : (int)c->bits_per_component;
        uint32_t midpoint = (sample_d > 0) ? (uint32_t)1u << (sample_d - 1) : 0u;

        unsigned bank = c5;
        bool valid_reference = false;
        if (c5 == 4u) {
            valid_reference = false;
        } else if (c->native_420 && (c5 == 2u || c5 == 3u)) {
            bank = 2u + (state->row % 2u);
            if (bank < 5u) valid_reference = state->previous_valid[bank];
        } else if (c->native_422) {
            bank = c5;
            if (bank < 5u) valid_reference = state->previous_valid[bank];
        } else {
            bank = c5;
            if (c5 < 3u) valid_reference = state->previous_valid[bank];
            else valid_reference = false;
        }

        const uint16_t *bank_ptr = (bank < 5u) ? previous[bank] : NULL;

        for (int i = 0; i < 32; i++) {
            int address = lb_clampi(in->read_base - 16 + i, 0, high);
            int bp_address = lb_clampi(in->bp_base - 16 + i, 0, high);
            uint32_t prev_val = midpoint;
            uint32_t bp_val = midpoint;
            if (valid_reference && bank_ptr != NULL) {
                if (address >= 0 && (unsigned)address < state->width)
                    prev_val = (uint32_t)bank_ptr[(unsigned)address];
                if (bp_address >= 0 && (unsigned)bp_address < state->width)
                    bp_val = (uint32_t)bank_ptr[(unsigned)bp_address];
            }
            out->previous[c5][i] = prev_val;
            out->block_prediction[c5][i] = bp_val;
        }
    }
}

void dsce_subc_line_tick(LineCState *state, const LineCIn *in, void *current,
                        FlagWriter current_valid, uint16_t *const previous[5],
                        uint16_t *const pending[5]) {
    const cfg_t *c = in->cfg;
    uint16_t (*cur)[4] = (uint16_t (*)[4])current;

    if (!in->rst_n || in->clear) {
        state->row = 0u;
        for (unsigned i = 0; i < state->capacity; i++) {
            current_valid.set(current_valid.context, i, false);
            cur[i][0] = 0u; cur[i][1] = 0u; cur[i][2] = 0u; cur[i][3] = 0u;
        }
        for (unsigned b = 0; b < 5u; b++) {
            for (unsigned x = 0; x < state->width; x++) {
                previous[b][x] = 0u;
                pending[b][x] = 0u;
            }
            state->previous_valid[b] = false;
        }
        return;
    }

    const int width = lb_width(c);
    const unsigned reference_width = (width > 0) ? (unsigned)width : 0u;

    if (in->commit) {
        unsigned base = in->commit_base;
        unsigned count = in->commit_count;
        if (count > 3u) count = 3u;
        for (unsigned i = 0; i < count; i++) {
            unsigned pos = base + i;
            if (pos >= state->capacity) continue;
            unsigned si = (i < 3u) ? i : 2u;
            for (unsigned ch = 0; ch < 4u; ch++)
                cur[pos][ch] = (uint16_t)in->commit_samples[si][ch];
            current_valid.set(current_valid.context, pos, true);
        }
    }

    if (in->advance) {
        const unsigned row_parity = state->row % 2u;

        /* Resolve how many banks and channels to run. */
        unsigned banks[5];
        unsigned bank_channel[5];
        unsigned num_banks = 0u;

        if (c->native_422) {
            for (unsigned ch = 0; ch < 4u; ch++) {
                banks[num_banks] = ch;
                bank_channel[num_banks] = ch;
                num_banks++;
            }
        } else if (c->native_420) {
            banks[0] = 0u; bank_channel[0] = 0u;
            banks[1] = 1u; bank_channel[1] = 1u;
            banks[2] = 2u + row_parity; bank_channel[2] = 2u;
            num_banks = 3u;
        } else {
            for (unsigned ch = 0; ch < 3u; ch++) {
                banks[num_banks] = ch;
                bank_channel[num_banks] = ch;
                num_banks++;
            }
        }

        /* Write committed current samples into pending quantized banks. */
        for (unsigned bi = 0; bi < num_banks; bi++) {
            unsigned bank = banks[bi];
            unsigned src_channel = bank_channel[bi];
            if (bank >= 5u) continue;

            unsigned limit = reference_width;
            if (limit > state->width) limit = state->width;

            int depth = lb_sample_depth(c, src_channel);
            uint16_t midpoint = (depth > 0) ? (uint16_t)(1u << (depth - 1)) : (uint16_t)0;
            uint16_t *pend = pending[bank];

            for (unsigned x = 0; x < limit; x++) {
                uint16_t sample = midpoint;
                if (x < state->capacity) sample = cur[x][src_channel];
                pend[x] = lb_linebank_sample(c, depth, (int)sample);
            }
            for (unsigned x = limit; x < state->width; x++)
                pend[x] = lb_linebank_sample(c, depth, (int)midpoint);
        }

        /* Copy each applicable pending bank to previous at advance. */
        for (unsigned bi = 0; bi < num_banks; bi++) {
            unsigned bank = banks[bi];
            if (bank >= 5u) continue;
            unsigned n = reference_width;
            if (n > state->width) n = state->width;
            if (n > 0u)
                memcpy(previous[bank], pending[bank], (size_t)n * sizeof(uint16_t));
            state->previous_valid[bank] = true;
        }

        for (unsigned i = 0; i < state->capacity; i++)
            current_valid.set(current_valid.context, i, false);
        state->row = (unsigned)(((int)state->row + 1) & 0xFFFF);
    }
}
