#include "storage_abi.h"

static inline int32_t dsce_clamp_i32(int32_t value, int32_t lo, int32_t hi) {
    if (value < lo) return lo;
    if (value > hi) return hi;
    return value;
}

static inline uint32_t dsce_clamp_u32(int32_t value, int32_t lo, int32_t hi) {
    return (uint32_t)dsce_clamp_i32(value, lo, hi);
}

static inline int32_t dsce_asr(int32_t value, unsigned amount) {
    return value >> amount;
}

void dsce_subc_datapath_init(const cfg_t* cfg, state_t* s) {
    state_t tmp;

    tmp = (state_t){0};

    tmp.isEncoder = 1;
    const bool subsampled = (cfg->native_420 != 0) || (cfg->native_422 != 0);
    tmp.sliceWidth = dsce_asr(cfg->slice_width, subsampled ? 1u : 0u);
    tmp.unitsPerGroup = (cfg->native_422 != 0) ? 4 : 3;
    tmp.numComponents = tmp.unitsPerGroup;
    tmp.numSsps = tmp.unitsPerGroup;
    tmp.pixelsInGroup = 3;
    tmp.ichIndicesInGroup = 3;
    tmp.native420 = cfg->native_420;
    tmp.firstFlat = -1;
    tmp.prevFirstFlat = -1;
    tmp.rcXformOffset = cfg->initial_offset + cfg->second_line_ofs_adj;

    for (int c = 0; c < 4; ++c) {
        tmp.cpntBitDepth[c] = cfg->bits_per_component;
        if (cfg->convert_rgb != 0 && (c == 1 || c == 2) && cfg->bits_per_component != 16) {
            tmp.cpntBitDepth[c] = cfg->bits_per_component + 1;
        }
        tmp.unitCType[c] = c;
        tmp.unitSspMap[c] = c;
        if (cfg->bits_per_component == 16) {
            tmp.maxSeSize[c] = 64;
        } else if (c == 0) {
            tmp.maxSeSize[c] = cfg->bits_per_component * 4 + 4;
        } else if (c == 3) {
            tmp.maxSeSize[c] = cfg->bits_per_component * 4;
        } else {
            tmp.maxSeSize[c] = (cfg->bits_per_component + cfg->convert_rgb) * 4;
        }
        for (int j = 0; j < 32; ++j) {
            if (c < tmp.numComponents) {
                tmp.history_pixel[c][j] = 1 << (tmp.cpntBitDepth[c] - 1);
            }
        }
    }

    for (int i = 0; i < 6; ++i) {
        tmp.ichIndexUnitMap[i] = i % 3;
    }
    if (cfg->native_422 != 0) {
        tmp.ichIndexUnitMap[0] = 3;
    }

    *s = tmp;
}

void dsce_subc_datapath_prepare(const cfg_t* cfg, const work_t* saved, const window_t* m, int x, int y, work_t* out) {
    work_t preparation;
    preparation = (work_t){0};

    preparation.s = saved->s;
    preparation.s.primaryQp = saved->s.prevQp;

    for (int i = 0; i < 4; ++i) {
        preparation.s.maxError[i] = 0;
        preparation.s.maxMidError[i] = 0;
        preparation.s.maxIchError[i] = 0;
    }
    preparation.s.vPos = y;

    for (int i = 0; i < 3; ++i) {
        preparation.s.origWithinQerr[i] = 1;
    }

    preparation.x = x;
    preparation.y = y;
    preparation.base = x;
    preparation.qp = preparation.s.primaryQp;
    preparation.next_quant = preparation.s.stQp;

    const int internal_width = (saved->s.sliceWidth != 0) ? saved->s.sliceWidth : 0;
    int valid_samples = internal_width - x;
    if (valid_samples > 3) valid_samples = 3;
    if (valid_samples < 0) valid_samples = 0;
    preparation.valid_samples = valid_samples;

    preparation.m = *m;

    if (cfg->native_422 != 0) {
        for (int i = 0; i < 32; ++i) {
            if (x + i >= internal_width) {
                preparation.m.orig[0][i] = m->orig[3][i];
            }
        }
    }

    *out = preparation;
}

void dsce_subc_datapath_start(const cfg_t* cfg, const work_t* saved, int group_x, DscEntropyC* out) {
    DscEntropyC result;

    DscEntropyC zero;
    dsc_datapath_entropy(true, true, false, cfg, saved, &zero);
    work_t zero_request = zero.work;
    zero_request.unit_index = 0;
    zero_request.s.hPos = group_x + 2;

    const int valid = (saved->valid_samples > 0) ? saved->valid_samples : 0;
    for (int i = 0; i < 3; ++i) {
        if (i >= valid) {
            const int src = (valid > 0) ? (valid - 1) : 0;
            zero_request.s.ichLookup[i] = saved->s.ichLookup[src];
        }
    }

    dsc_datapath_entropy(true, false, dsc_datapath_choose(cfg, &zero_request), cfg, &zero_request, &result);
    *out = result;
}

void dsce_subc_datapath_remaining(const cfg_t* cfg, const work_t* saved, const DscCodeC* code, DscEntropyC* out) {
    DscEntropyC o;
    o.work = *saved;
    o.code = *code;

    const int units = saved->s.unitsPerGroup;
    for (int u = 1; u < 4; ++u) {
        if (u < units) {
            work_t request = *saved;
            request.unit_index = u;
            DscEntropyC rest;
            dsc_datapath_entropy(true, false, false, cfg, &request, &rest);
            o.work.s.numBits += rest.work.s.numBits - saved->s.numBits;
            o.work.s.midpointSelected[u] = rest.work.s.midpointSelected[u];
            o.work.s.predictedSize[u] = rest.work.s.predictedSize[u];
            o.work.s.rcSizeUnit[u] = rest.work.s.rcSizeUnit[u];
            for (int ssp = 0; ssp < 4; ++ssp) {
                o.code.bits[ssp] |= rest.code.bits[ssp];
                o.code.length[ssp] = (uint32_t)(
                    (int32_t)o.code.length[ssp] +
                    (int32_t)rest.code.length[ssp]);
            }
        }
    }

    o.work.s.bufferFullness += o.work.s.numBits - saved->s.prevNumBits;
    o.work.s.codedGroupSize = o.work.s.numBits - saved->s.prevNumBits;
    o.work.s.prevPrimaryQp = saved->s.primaryQp;
    o.work.s.groupCountLine += 1;

    *out = o;
}

void dsce_subc_datapath_pixel(const cfg_t* cfg, uint32_t sample[4]) {
    uint32_t out[4];
    out[0] = sample[0];
    out[1] = sample[1];
    out[2] = sample[2];
    out[3] = sample[3];

    const int bpc = cfg->bits_per_component;
    const int32_t maximum = (1 << bpc) - 1;

    int32_t co = (int32_t)sample[1] - (1 << bpc);
    int32_t cg = (int32_t)sample[2] - (1 << bpc);
    if (bpc == 16) {
        co = ((int32_t)sample[1] - 32768) * 2;
        cg = ((int32_t)sample[2] - 32768) * 2;
    }

    const int32_t temporary_value = (int32_t)sample[0] - (cg >> 1);

    if (cfg->convert_rgb != 0) {
        out[0] = dsce_clamp_u32(co + temporary_value - (co >> 1), 0, maximum);
        out[1] = dsce_clamp_u32(cg + temporary_value, 0, maximum);
        out[2] = dsce_clamp_u32(temporary_value - (co >> 1), 0, maximum);
    }
    out[3] = sample[3];

    sample[0] = out[0];
    sample[1] = out[1];
    sample[2] = out[2];
    sample[3] = out[3];
}
