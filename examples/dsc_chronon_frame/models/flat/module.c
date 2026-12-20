#include "flatness_api.h"
#include "pqr_bindings.h"

/*
 * dsce_flatness : independent translation unit
 *
 * Models the Slang AST for module dsce_flatness (flatness_step).
 *
 *   - result = request (whole-struct copy, preserving untouched members)
 *   - signal_enabled = flatness_min_qp <= request.qp <= flatness_max_qp
 *   - If !enable: nothing else changes.
 *   - If enable:
 *       * If signal_enabled && (groupCount % 4 == 3):
 *           prevIsFlat = (firstFlat >= 0)
 *           prevFirstFlat = -1
 *           for i in 0..3, while !found:
 *               kind = flat_kind(cfg, request, request.x + (i+1)*3)
 *               if prevIsFlat == 0 && kind != 0:
 *                   prevFirstFlat = i
 *                   prevFlatnessType = kind - 1
 *                   found = 1
 *               else:
 *                   prevIsFlat = kind
 *       * else if !signal_enabled && (groupCount % 4 == 3):
 *           prevFirstFlat = -1
 *       * else if (groupCount % 4 == 0):
 *           firstFlat    = request.s.prevFirstFlat
 *           flatnessType = request.s.prevFlatnessType
 *       * origIsFlat = (firstFlat >= 0) &&
 *                      (groupCount % 4 == firstFlat)
 *       * If request.x >= sliceWidth - 1:
 *           origIsFlat    = 1
 *           flatnessType  = 1
 *       * If origIsFlat && (request.primaryQp < rc_range_parameters[14].range_max_qp):
 *           if flatnessType == 0 || request.primaryQp < cmark cfg->somewhat_flat_qp_thresh:
 *               stQp   = imax(request.stQp   - cfg->somewhat_flat_qp_delta, 0)
 *               prevQp = imax(request.prevQp - cfg->somewhat_flat_qp_delta, 0)
 *           else:
 *               stQp   = cfg->very_flat_qp
 *               prevQp = cfg->very_flat_qp
 *
 * The C source model (dsce_flatness.c) has an optional dsc_version_minor-==1
 * branch that modifies only stQp; the Slang AST for the flatness module
 * unconditionally performs the non-1 behaviour above (stQp and prevQp),
 * so we follow the AST as required.
 */

/* Local helpers. */
static int flat_imax(int a, int b) { return a > b ? a : b; }
static int flat_imin(int a, int b) { return a < b ? a : b; }

/* orig_at: bound-clamped index into window.orig[component]. */
static int flat_orig_at(const window_t* w, int component, int position, int base) {
    return orig_at(w, component, position, base);
}

/* flat_kind: returns 0 (not flat), 1 (somewhat flat), 2 (very flat). */
static int flat_kind(const cfg_t* cfg, const work_t* w, int position) {
    const state_t* s = &w->s;
    const int q = flat_imax(s->primaryQp - cfg->somewhat_flat_qp_delta, 0);
    int pass;
    int c;

    /* If group starts past the end of the slice, it can't be flat. */
    if (position + 1 >= s->sliceWidth) return 0;

    for (pass = 0; pass < 2; ++pass) {
        int very_flat     = 1;
        int somewhat_flat = 1;

        for (c = 0; c < 4; ++c) {
            if (c < s->numComponents) {
                int low_value  = 99999;
                int high_value = -1;
                int threshold;
                int i;
                for (i = 0; i < 7; ++i) {
                    if ((pass == 0 && i < 4) ||
                        (pass == 1 && i >= 1)) {
                        int v = flat_orig_at(&w->m, c, position + i, w->base);
                        low_value  = flat_imin(low_value,  v);
                        high_value = flat_imax(high_value, v);
                    }
                }
                threshold = flat_imax((int)cfg->flatness_det_thresh,
                                      1 << qlevel_of(cfg, s, q, c));
                if (high_value - low_value > threshold)   somewhat_flat = 0;
                if (high_value - low_value > cfg->flatness_det_thresh) very_flat = 0;
            }
        }
        if (very_flat)     return 2;
        if (somewhat_flat) return 1;
        /* Skip flatness check 2 if it only contains a single pixel. */
        if (position + 2 >= s->sliceWidth) return 0;
    }
    return 0;
}

void flatness_step(bool enabled, const cfg_t* cfg, const work_t* request, work_t* result) {
    int signal_enabled;
    int found;
    int i;

    if (!cfg || !request || !result) return;

    /* Whole-struct copy: preserves all untouched members. */
    *result = *request;

    found = 0;
    signal_enabled = (request->qp >= cfg->flatness_min_qp) &&
                     (request->qp <= cfg->flatness_max_qp);

    if (!enabled) return;

    if (signal_enabled && ((request->s.groupCount % 4) == 3)) {
        result->s.prevIsFlat    = (request->s.firstFlat >= 0);
        result->s.prevFirstFlat = -1;
        for (i = 0; i < 4; ++i) {
            int kind;
            if (found) break;
            kind = flat_kind(cfg, request,
                             request->x + (i + 1) * 3);
            if (result->s.prevIsFlat == 0 && kind != 0) {
                result->s.prevFirstFlat     = i;
                result->s.prevFlatnessType  = kind - 1;
                found = 1;
            } else {
                result->s.prevIsFlat = kind;
            }
        }
    } else if (!signal_enabled && ((request->s.groupCount % 4) == 3)) {
        result->s.prevFirstFlat = -1;
    } else if ((request->s.groupCount % 4) == 0) {
        result->s.firstFlat      = request->s.prevFirstFlat;
        result->s.flatnessType   = request->s.prevFlatnessType;
    }

    result->s.origIsFlat = 0;
    if (result->s.firstFlat >= 0 &&
        ((request->s.groupCount % 4) == result->s.firstFlat)) {
        result->s.origIsFlat = 1;
    }

    if (request->x >= request->s.sliceWidth - 1) {
        result->s.origIsFlat  = 1;
        result->s.flatnessType = 1;
    }

    if (result->s.origIsFlat != 0 &&
        (request->s.primaryQp < cfg->rc_range_parameters[14].range_max_qp)) {
        if (result->s.flatnessType == 0 ||
            (request->s.primaryQp < cfg->somewhat_flat_qp_thresh)) {
            result->s.stQp   = flat_imax(request->s.stQp   - cfg->somewhat_flat_qp_delta, 0);
            result->s.prevQp = flat_imax(request->s.prevQp - cfg->somewhat_flat_qp_delta, 0);
        } else {
            result->s.stQp   = cfg->very_flat_qp;
            result->s.prevQp = cfg->very_flat_qp;
        }
    }
}
