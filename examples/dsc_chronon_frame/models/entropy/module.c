#include "pqr_bindings.h"
#include "slang_abi.h"
#include <stdint.h>
#include <stdbool.h>

/* Pure C11 translation of dsc::entropy (dsce_entropy).
 * Model old-state and edge semantics of the Slang AST. No allocation,
 * no globals, no C++. */

static int de_min(int a, int b) { return a < b ? a : b; }
static int de_max(int a, int b) { return a > b ? a : b; }
static int de_clamp(int v, int lo, int hi) { return v > hi ? hi : (v < lo ? lo : v); }
static int de_sx32(uint32_t v) { return (int)v; }

static int de_bit_length_of(int value) {
    int result = 0;
    int i;
    for (i = 0; i < 31; ++i) {
        if ((value >> i) != 0) result = i + 1;
    }
    return result;
}

static int de_residual_size(int value) {
    int v;
    if (value == 0) return 0;
    v = (value < 0) ? (~value) : value;
    return de_bit_length_of(v) + 1;
}

static int de_adjusted_size_of(const cfg_t* cfg, const state_t* s, int unit_index) {
    int c, nlevel, plevel, raw, hi;
    c = de_sx32(s->unitCType[unit_index]);
    nlevel = qlevel_of(cfg, s, s->primaryQp, c);
    plevel = qlevel_of(cfg, s, s->prevPrimaryQp, c);
    raw = de_sx32(s->predictedSize[unit_index]) + plevel - nlevel;
    hi = de_sx32(s->cpntBitDepth[c]) - nlevel - 1;
    return de_clamp(raw, 0, hi);
}

static int de_maximum_residual_of(const cfg_t* cfg, const state_t* s, int c) {
    return de_sx32(s->cpntBitDepth[c]) - qlevel_of(cfg, s, s->primaryQp, c);
}

static void de_append_code(unsigned __int128 bits[4], uint32_t lengths[4], int ssp, int value, int count) {
    unsigned __int128 mask, cur, shifted;
    int sh;
    if (ssp < 0 || ssp > 3) return;
    if (count <= 0) return;
    sh = (count > 128) ? 128 : count;
    mask = (sh >= 128) ? ~((unsigned __int128)0)
                       : ((((unsigned __int128)1) << sh) - ((unsigned __int128)1));
    cur = bits[ssp];
    shifted = (sh >= 128) ? ((unsigned __int128)0) : (cur << sh);
    bits[ssp] = shifted | (((unsigned __int128)((uint32_t)value)) & mask);
    lengths[ssp] = (uint32_t)(de_sx32(lengths[ssp]) + count);
}

void dsce_subc_entropy(bool enabled, bool initialize, bool ich_preferred,
                       const cfg_t* cfg, const work_t* request,
                       work_t* result, unsigned __int128 bits[4], uint32_t lengths[4])
{
    const state_t* old;
    state_t* rs;
    int u, c, ssp, qp;
    int level, adjusted, maximum, size, prefix_value, maximum_prefix;
    int required[3];
    int group_bits, fullness;
    bool disallow_ich, all_within, ich_selected, short_ich_unit;
    int i, k;

    *result = *request;
    for (k = 0; k < 4; ++k) { bits[k] = 0; lengths[k] = 0; }

    old = &request->s;
    rs = &result->s;

    u = request->unit_index;
    c = 0;
    ssp = 0;
    qp = request->s.primaryQp;
    level = 0;
    adjusted = 0;
    maximum = 0;
    size = 0;
    prefix_value = 0;
    maximum_prefix = 0;
    required[0] = 0; required[1] = 0; required[2] = 0;
    group_bits = 0;
    fullness = request->s.bufferFullness;
    disallow_ich = false;
    all_within = true;
    ich_selected = false;
    short_ich_unit = false;

    if (enabled && initialize) {
        for (k = 0; k < 4; ++k) rs->midpointSelected[k] = 0;
        rs->prevNumBits = old->numBits;
        rs->forceMpp = 0;
        group_bits = (3 * cfg->bits_per_pixel + 15) >> 4;
        {
            const bool frac = ((cfg->bits_per_pixel * old->sliceWidth) & 15) != 0;
            const int chunk_target = cfg->chunk_size * 8;
            if ((frac && (old->numBitsChunk + group_bits + 8) == chunk_target) ||
                ((old->numBitsChunk + group_bits + 8) > chunk_target)) {
                fullness = fullness - 8;
                if (fullness < group_bits - old->unitsPerGroup) rs->forceMpp = 1;
            } else if ((cfg->vbr_enable == 0) && (old->pixelCount >= cfg->initial_xmit_delay)) {
                if (fullness < group_bits - old->unitsPerGroup) rs->forceMpp = 1;
            }
        }
    } else if (enabled) {
        c = de_sx32(old->unitCType[u]);
        ssp = de_sx32(old->unitSspMap[u]);
        level = qlevel_of(cfg, old, qp, c);
        adjusted = de_adjusted_size_of(cfg, old, u);
        disallow_ich = (cfg->bits_per_component == 16 && u == 0 && (3 * level) <= (3 - adjusted));

        if (u == 0) rs->prevIchSelected = old->ichSelected;

        if ((u == 0) && (((uint32_t)old->groupCount % 4u) == 3u) &&
            (qp >= cfg->flatness_min_qp) && (qp <= cfg->flatness_max_qp)) {
            de_append_code(bits, lengths, ssp, (old->prevFirstFlat >= 0) ? 1 : 0, 1);
            rs->numBits = rs->numBits + 1;
        }

        if ((u == 0) && (((uint32_t)old->groupCount % 4u) == 0u) && (old->firstFlat >= 0)) {
            if (qp >= cfg->somewhat_flat_qp_thresh) {
                de_append_code(bits, lengths, ssp, old->flatnessType, 1);
                rs->numBits = rs->numBits + 1;
            } else {
                rs->flatnessType = 0;
            }
            de_append_code(bits, lengths, ssp, old->firstFlat, 2);
            rs->numBits = rs->numBits + 2;
        }

        short_ich_unit = (u > 0) && (old->ichSelected != 0);

        if (short_ich_unit) {
            for (i = 0; i < 3; ++i) {
                if (de_sx32(old->ichIndexUnitMap[i]) == u) {
                    de_append_code(bits, lengths, ssp, de_sx32(old->ichLookup[i]), 5);
                    rs->numBits = rs->numBits + 5;
                }
            }
        } else {
            for (i = 0; i < 3; ++i) {
                required[i] = de_residual_size(de_sx32(old->quantizedResidual[u][i]));
                maximum = de_max(maximum, required[i]);
                if (old->origWithinQerr[i] == 0) all_within = false;
            }

            {
                const int bpc_c = de_sx32(old->cpntBitDepth[c]);
                if ((old->forceMpp != 0) || (maximum >= bpc_c - level)) {
                    maximum = bpc_c - level;
                    for (i = 0; i < 3; ++i) required[i] = maximum;
                }
            }

            size = de_max(adjusted, maximum);
            prefix_value = de_max(maximum - adjusted, 0);
            if ((u == 0) && (rs->prevIchSelected != 0) && !disallow_ich) {
                prefix_value = prefix_value + 1;
            }

            rs->ichSelected = 0;

            {
                const int escape_size = de_sx32(old->cpntBitDepth[0]) + 1 - qlevel_of(cfg, old, qp, 0);
                const int alternate_prefix = (rs->prevIchSelected != 0) ? 0 : (escape_size - adjusted);

                if ((u == 0) && all_within && (old->forceMpp == 0) && !disallow_ich) {
                    ich_selected = ich_preferred;
                }

                if (ich_selected) {
                    rs->ichSelected = 1;
                    if (rs->prevIchSelected != 0) {
                        de_append_code(bits, lengths, ssp, 1, alternate_prefix + 1);
                        rs->numBits = rs->numBits + (alternate_prefix + 1);
                    } else {
                        de_append_code(bits, lengths, ssp, 0, alternate_prefix);
                        rs->numBits = rs->numBits + alternate_prefix;
                    }
                    for (i = 0; i < 3; ++i) {
                        if (de_sx32(old->ichIndexUnitMap[i]) == u) {
                            de_append_code(bits, lengths, ssp, de_sx32(old->ichLookup[i]), 5);
                            rs->numBits = rs->numBits + 5;
                        }
                    }
                    for (k = 0; k < 4; ++k) rs->rcSizeUnit[k] = 0;
                    rs->rcSizeUnit[0] = 16;
                } else {
                    maximum_prefix = de_maximum_residual_of(cfg, old, c) +
                                     ((u == 0 && !disallow_ich) ? 1 : 0) - adjusted;

                    if (cfg->bits_per_component == 16 && u == 0 && level == 0 && disallow_ich &&
                        ((maximum_prefix + 48) > 61)) {
                        maximum_prefix = 13;
                        prefix_value = 13;
                        maximum = de_sx32(old->cpntBitDepth[c]) - level;
                        size = maximum;
                        for (i = 0; i < 3; ++i) required[i] = maximum;
                    }

                    if (prefix_value == maximum_prefix) {
                        de_append_code(bits, lengths, ssp, 0, maximum_prefix);
                        rs->numBits = rs->numBits + maximum_prefix;
                    } else {
                        de_append_code(bits, lengths, ssp, 1, prefix_value + 1);
                        rs->numBits = rs->numBits + (prefix_value + 1);
                    }

                    for (i = 0; i < 3; ++i) {
                        if (maximum == de_sx32(old->cpntBitDepth[c]) - level) {
                            de_append_code(bits, lengths, ssp, de_sx32(old->quantizedResidualMid[u][i]), size);
                            rs->numBits = rs->numBits + size;
                            rs->midpointSelected[u] = 1;
                        } else {
                            de_append_code(bits, lengths, ssp, de_sx32(old->quantizedResidual[u][i]), size);
                            rs->numBits = rs->numBits + size;
                            rs->midpointSelected[u] = 0;
                        }
                    }

                    rs->rcSizeUnit[u] = (int32_t)(maximum * 3 + 1);
                    {
                        const int pred = (2 + required[0] + required[1] + 2 * required[2]) >> 2;
                        rs->predictedSize[u] = (int32_t)pred;
                    }
                }
            }
        }
    }
}
