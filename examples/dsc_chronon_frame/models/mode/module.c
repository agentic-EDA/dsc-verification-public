#include <stdbool.h>
#include "slang_abi.h"
#include "pqr_bindings.h"

#define DSCE_MAX_UNITS_PER_GROUP 4
#define DSCE_SAMPLES_PER_UNIT 3

bool dsce_subc_choose_mode(const cfg_t* cfg, const work_t* work);
void dsce_subc_commit_mode(const work_t* request, work_t* result);

static int dsce_mini(int a, int b) { return a < b ? a : b; }
static int dsce_maxi(int a, int b) { return a > b ? a : b; }

static int dsce_clampv(int value, int low, int high) {
    if (value > high) return high;
    if (value < low) return low;
    return value;
}

static int dsce_bit_length(int value) {
    int result = 0;
    int i;
    for (i = 0; i < 31; ++i) {
        if ((value >> i) != 0) result = i + 1;
    }
    return result;
}

static int dsce_residual_size(int value) {
    if (value == 0) return 0;
    return dsce_bit_length(value < 0 ? ~value : value) + 1;
}

static int dsce_orig_at(const work_t* w, int component, int position) {
    const int idx = dsce_clampv(position - w->base, 0, 31);
    return w->m.orig[component][idx];
}

static int dsce_adjusted_size(const cfg_t* cfg, const state_t* s, int unit_index) {
    const int c = s->unitCType[unit_index];
    const int new_level = qlevel_of(cfg, s, s->primaryQp, c);
    const int previous_level = qlevel_of(cfg, s, s->prevPrimaryQp, c);
    return dsce_clampv(s->predictedSize[unit_index] + previous_level - new_level,
                       0, s->cpntBitDepth[c] - new_level - 1);
}

static int dsce_maximum_residual(const cfg_t* cfg, const state_t* s, int c) {
    return s->cpntBitDepth[c] - qlevel_of(cfg, s, s->primaryQp, c);
}

static int dsce_unit_required(const state_t* s, int u) {
    int size = 0;
    int i;
    for (i = 0; i < DSCE_SAMPLES_PER_UNIT; ++i)
        size = dsce_maxi(size, dsce_residual_size(s->quantizedResidual[u][i]));
    return size;
}

static int dsce_estimated_bits(const cfg_t* cfg, const work_t* w) {
    const state_t* s = &w->s;
    int maximum[DSCE_MAX_UNITS_PER_GROUP];
    int count = 0;
    int u, i;
    for (u = 0; u < DSCE_MAX_UNITS_PER_GROUP; ++u) {
        maximum[u] = 0;
        if (u < s->unitsPerGroup) {
            for (i = 0; i < DSCE_SAMPLES_PER_UNIT; ++i) {
                if ((s->hPos + i - 2 + s->unitStartHPos[u]) < s->sliceWidth)
                    maximum[u] = dsce_maxi(maximum[u], dsce_residual_size(s->quantizedResidual[u][i]));
            }
            maximum[u] = dsce_mini(maximum[u], dsce_maximum_residual(cfg, s, s->unitCType[u]));
        }
    }
    for (u = 0; u < DSCE_MAX_UNITS_PER_GROUP; ++u) {
        if (u < s->unitsPerGroup) {
            const int c = s->unitCType[u];
            const int prediction_size = dsce_adjusted_size(cfg, s, u);
            const int limit_bits = dsce_maximum_residual(cfg, s, c);
            if (maximum[u] < prediction_size) {
                count += 1 + DSCE_SAMPLES_PER_UNIT * prediction_size;
            } else if (maximum[u] == limit_bits && u != 0) {
                count += (maximum[u] - prediction_size) + DSCE_SAMPLES_PER_UNIT * maximum[u];
            } else {
                count += 1 + (maximum[u] - prediction_size) + DSCE_SAMPLES_PER_UNIT * maximum[u];
            }
        }
    }
    if (maximum[0] < dsce_maximum_residual(cfg, s, 0) && s->prevIchSelected != 0)
        ++count;
    return count;
}

static int dsce_flat_kind(const cfg_t* cfg, const work_t* w, int position) {
    const state_t* s = &w->s;
    const int q = dsce_maxi(s->primaryQp - cfg->somewhat_flat_qp_delta, 0);
    int pass;
    if (position + 1 >= s->sliceWidth) return 0;
    for (pass = 0; pass < 2; ++pass) {
        bool very_flat = true;
        bool somewhat_flat = true;
        int c;
        for (c = 0; c < 4; ++c) {
            if (c < s->numComponents) {
                int low_value = 99999;
                int high_value = -1;
                int i;
                for (i = 0; i < 7; ++i) {
                    if ((pass == 0 && i < 4) || (pass == 1 && i >= 1)) {
                        const int p = dsce_orig_at(w, c, position + i);
                        low_value = dsce_mini(low_value, p);
                        high_value = dsce_maxi(high_value, p);
                    }
                }
                const int threshold = dsce_maxi(cfg->flatness_det_thresh, 1 << qlevel_of(cfg, s, q, c));
                if (high_value - low_value > threshold) somewhat_flat = false;
                if (high_value - low_value > cfg->flatness_det_thresh) very_flat = false;
            }
        }
        if (very_flat) return 2;
        if (somewhat_flat) return 1;
        if (position + 2 >= s->sliceWidth) return 0;
    }
    return 0;
}

static bool dsce_choose_ich(const cfg_t* cfg, const work_t* w, int adjusted, int escape_size) {
    const state_t* s = &w->s;
    int p_error = 0;
    int ich_error = 0;
    int p_bits;
    bool size_ok, err_ok;
    int u;
    const int ich_bits = (s->prevIchSelected != 0 ? 1 : (escape_size - adjusted)) + 15;
    for (u = 0; u < DSCE_MAX_UNITS_PER_GROUP; ++u) {
        if (u < s->unitsPerGroup) {
            const int c = s->unitCType[u];
            const int err = (dsce_unit_required(s, u) >= dsce_maximum_residual(cfg, s, c))
                ? s->maxMidError[u] : s->maxError[u];
            p_error += dsce_bit_length(err);
            ich_error += dsce_bit_length(s->maxIchError[u]);
        }
    }
    p_bits = dsce_estimated_bits(cfg, w);
    size_ok = (ich_bits + 4 * ich_error) < (p_bits + 4 * p_error);
    err_ok = (dsce_flat_kind(cfg, w, s->hPos) != 2) || (ich_error <= p_error);
    return size_ok && err_ok;
}

bool dsce_subc_choose_mode(const cfg_t* cfg, const work_t* request) {
    work_t decision = *request;
    int escape_size, adjusted;
    decision.s.prevIchSelected = request->s.ichSelected;
    escape_size = request->s.cpntBitDepth[0] + 1
        - qlevel_of(cfg, &request->s, request->s.primaryQp, 0);
    adjusted = dsce_adjusted_size(cfg, &request->s, 0);
    return dsce_choose_ich(cfg, &decision, adjusted, escape_size);
}

void dsce_subc_commit_mode(const work_t* request, work_t* result) {
    int i, u, k;
    *result = *request;
    for (i = 0; i < 3; ++i) {
        for (u = 0; u < DSCE_MAX_UNITS_PER_GROUP; ++u) {
            if (u < request->s.unitsPerGroup) {
                const int c = request->s.unitCType[u];
                if (request->s.midpointSelected[u] != 0 && i <= request->valid_samples) {
                    result->m.curr[c][16 + i] = request->s.midpointRecon[u][i];
                }
            }
        }
        if (request->s.ichSelected != 0) {
            for (k = 0; k < 4; ++k) {
                if (k < request->s.numComponents)
                    result->m.curr[k][16 + i] = request->s.ichPixels[i][k];
            }
        }
    }
    for (k = 0; k < 4; ++k) {
        if (k < request->s.numComponents)
            result->s.leftRecon[k] = result->m.curr[k][16 + request->valid_samples - 1];
    }
}
