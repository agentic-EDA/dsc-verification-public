/*
 * dsce_pred_quant_recon.c
 *
 * Pure C11 translation unit implementing the Slang AST model
 * dsce_pred_quant_recon (predict + quantize + reconstruct datapath).
 *
 * Provides:
 *   void dsce_pred_quant_recon_active(const cfg_t*, const work_t*, work_t*)
 *   void dsce_pred_quant_recon_step  (const cfg_t*, const work_t*, work_t*)
 */

#include <stdint.h>
#include <string.h>

#include "pqr_bindings.h"

#ifdef DSC_PQR_SELECTION_PROBE
void dsc_pqr_selection_probe(int unit, int component, int predictor, int bank, int prediction);
#endif

/* Signed reinterpretation of a 32-bit value, matching $signed/sx(). */
static int sx(int value)
{
    return (int)(int32_t)(uint32_t)value;
}

/* Depth clamp helper: saturation to [0, 2^depth - 1] (MN_IQ_RECON). */
static int recon_clamp_top(int depth)
{
    return (int)(((uint32_t)1u << (uint32_t)depth) - 1u);
}

/* 1 << level as an int, matching the hardware shift width. */
static int qdiv_of(int level)
{
    return (int)((uint32_t)1u << (uint32_t)level);
}

/* Sample prediction (MN_MMAP / MN_BLOCK_PRED / left predictor). */
static int sample_predict(const state_t *s, const window_t *w, int cpnt,
    int prev_bank, int x, int window_base, int pred_type, int level, int unit)
{
    const int pos = x / 3 * 3;
    const int qdiv = qdiv_of(level);
    const int a = curr_at(w, cpnt, pos - 1, window_base);
    const int r0 = sx(s->quantizedResidual[unit][0]);
    const int cpnt_max = recon_clamp_top(s->cpntBitDepth[cpnt]);
    int p;

    switch (pred_type) {
    case 0: { /* PT_MAP */
        const int half = qdiv / 2;
        const int c = prev_at(w, prev_bank, pos - 1, window_base);
        const int b = prev_at(w, prev_bank, pos, window_base);
        const int d = prev_at(w, prev_bank, pos + 1, window_base);
        const int e = prev_at(w, prev_bank, pos + 2, window_base);

        const int filt_c = (prev_at(w, prev_bank, pos - 2, window_base) + 2 * c + b + 2) >> 2;
        const int filt_b = (c + 2 * b + d + 2) >> 2;
        const int filt_d = (b + 2 * d + e + 2) >> 2;
        const int filt_e = (d + 2 * e + prev_at(w, prev_bank, pos + 3, window_base) + 2) >> 2;

        int blend_c = c + clampi(filt_c - c, -half, half);
        const int blend_b = b + clampi(filt_b - b, -half, half);
        const int blend_d = d + clampi(filt_d - d, -half, half);
        const int blend_e = e + clampi(filt_e - e, -half, half);

        if (x / 3 == 0)
            blend_c = a;

        if (x % 3 == 0)
            p = clampi(a + blend_b - blend_c, mini(a, blend_b), maxi(a, blend_b));
        else if (x % 3 == 1)
            p = clampi(a + blend_d - blend_c + r0 * qdiv,
                mini(mini(a, blend_b), blend_d), maxi(maxi(a, blend_b), blend_d));
        else
            p = clampi(a + blend_e - blend_c
                    + (r0 + sx(s->quantizedResidual[unit][1])) * qdiv,
                mini(mini(a, blend_b), mini(blend_d, blend_e)),
                maxi(maxi(a, blend_b), maxi(blend_d, blend_e)));
        break;
    }
    case 1: /* PT_LEFT */
        p = a;
        if (x % 3 == 1)
            p = clampi(a + r0 * qdiv, 0, cpnt_max);
        else if (x % 3 == 2)
            p = clampi(a + (r0 + sx(s->quantizedResidual[unit][1])) * qdiv,
                       0, cpnt_max);
        break;
    default: /* PT_BLOCK+ofs */
        p = curr_at(w, cpnt, maxi(x - 1 - (pred_type - 2), -5), window_base);
        break;
    }

    return pred_type == 1 ? clampi(p, 0, cpnt_max) : p;
}

/* Midpoint predictor value (MN_MIDPOINT_PRED). */
static int find_midpoint(const state_t *s, int cpnt, int level)
{
    int range = recon_clamp_top(s->cpntBitDepth[cpnt]) + 1;
    return range / 2
         + (int)((uint32_t)sx(s->leftRecon[cpnt])
                 % ((uint32_t)1u << (uint32_t)level));
}

/* Shared datapath body for both entry points. */
static void pqr_datapath(const cfg_t *cfg, const work_t *request, work_t *result)
{
    int u;
    for (u = 0; u < 4 && u < request->s.unitsPerGroup; ++u) {
        int c = sx(request->s.unitCType[u]);
        int x = request->x;
        int y = request->y;
        int si = request->sample_index;
        int level = qlevel_of(cfg, &request->s, request->qp, c);
        int depth = sx(request->s.cpntBitDepth[c]);
        int pred_type;
        int bank;
        int prediction;
        int source;
        int error;
        int quantized;
        int recon;
        int mid_pred;
        int mid_error;
        int mid_residual;
        int width;
        int quantized_mid;
        int mid_recon;
        int dist;
        int mid_dist;
        int slot;

        if (cfg->native_420 && c == 2) {
            bank = 2 + (int)((uint32_t)y % 2u);
            pred_type = (y <= 1) ? 1 : 0;
        } else {
            pred_type = (y == 0) ? 1 : request->m.pred_sel;
            bank = c;
        }

        prediction = sample_predict(&request->s, &request->m, c, bank, x,
                                    request->base, pred_type, level, u);
        source = orig_at(&request->m, c, x, request->base);

#ifdef DSC_PQR_SELECTION_PROBE
        dsc_pqr_selection_probe(u, c, pred_type, bank, prediction);
#endif

        error = source - prediction;
        quantized = quantize(error, level);
        recon = prediction + quantized * qdiv_of(level);

        mid_pred = find_midpoint(&request->s, c, level);

        mid_error = source - mid_pred;
        mid_residual = quantize(mid_error, level);
        width = depth - level;
        if (width > 0) {
            int rmax = (int)(((uint32_t)1u << (uint32_t)((uint32_t)width - 1u)) - 1u);
            int rmin = -(int)((uint32_t)1u << (uint32_t)((uint32_t)width - 1u));
            mid_residual = clampi(mid_residual, rmin, rmax);
        }
        quantized_mid = mid_residual;
        mid_recon = mid_pred + quantized_mid * qdiv_of(level);

        recon = clampi(recon, 0, recon_clamp_top(depth));
        mid_recon = clampi(mid_recon, 0, recon_clamp_top(depth));

        result->s.quantizedResidual[u][si] = quantized;
        result->s.quantizedResidualMid[u][si] = quantized_mid;
        result->s.midpointRecon[u][si] = mid_recon;
        slot = clampi((x - request->base) + 16, 0, 31);
        result->m.curr[c][slot] = recon;

        dist = abs_i(source - recon);
        mid_dist = abs_i(source - mid_recon);
        if (!cfg->full_ich_err_precision) {
            dist >>= (cfg->bits_per_component - 8);
            mid_dist >>= (cfg->bits_per_component - 8);
        }

        result->s.maxError[u] = maxi(sx(request->s.maxError[u]), dist);
        result->s.maxMidError[u] = maxi(sx(request->s.maxMidError[u]), mid_dist);
    }
}

void dsce_pred_quant_recon_active(const cfg_t *cfg, const work_t *request,
                                  work_t *result)
{
    *result = *request;
    pqr_datapath(cfg, request, result);
}

void dsce_pred_quant_recon_step(const cfg_t *cfg, const work_t *request,
                                work_t *result)
{
    *result = *request;
    pqr_datapath(cfg, request, result);
}
