#include "slang_abi.h"
#include "pqr_bindings.h"

/* Pure C11 translation of dsc::ich for dsce_ich.
 * Exported ABI:
 *   void dsce_subc_ich(bool enabled, bool query, const cfg_t*, const work_t*, work_t*);
 */

#define DSCE_ICH_SIZE   32
#define DSCE_ICH_ABOVE  7
#define DSCE_ICH_RES    25   /* DSCE_ICH_SIZE - DSCE_ICH_ABOVE */

typedef struct {
    uint32_t v[4];
} dsce_pixel_t;

static int dsce_imin(int a, int b) { return a < b ? a : b; }
static int dsce_imax(int a, int b) { return a > b ? a : b; }
static int dsce_iabs(int a) { return a < 0 ? -a : a; }
static int dsce_clamp(int v, int lo, int hi) { return v > hi ? hi : (v < lo ? lo : v); }

static int dsce_orig_at_w(const work_t* w, int c, int x)
{
    return orig_at(&w->m, c, x, w->base);
}

static int dsce_curr_at_w(const work_t* w, int c, int x)
{
    return curr_at(&w->m, c, x, w->base);
}

static int dsce_prev_at_w(const work_t* w, int c, int x)
{
    return prev_at(&w->m, c, x, w->base);
}

static bool dsce_first_line(const cfg_t* cfg, const work_t* w)
{
    return (w->y == 0) || (cfg->native_420 != 0 && w->y == 1);
}

/* Mirror of dsce_ich_history_lookup from the Slang AST. */
static void dsce_history_lookup(const cfg_t* cfg, const work_t* w, int entry,
                                int position, dsce_pixel_t* p)
{
    int c;
    int center;
    int width;
    int bank;
    bool flf;

    for (c = 0; c < 4; ++c)
        p->v[c] = 0u;

    flf = dsce_first_line(cfg, w);

    center = (position / 3) * 3 + 1;
    width = w->s.sliceWidth;
    if (cfg->native_420 != 0 || cfg->native_422 != 0)
        center = dsce_clamp(center, 2, width - 1 - 2);
    else
        center = dsce_clamp(center, DSCE_ICH_ABOVE / 2, width - 1 - (DSCE_ICH_ABOVE / 2));

    bank = 2 + ((unsigned)w->y % 2u);

    if (!flf && entry >= DSCE_ICH_RES) {
        const int offset = (entry - DSCE_ICH_RES + 1) >> 1;
        const bool odd = (((unsigned)(entry - DSCE_ICH_RES) % 2u) != 0u);

        if (cfg->native_420 != 0) {
            if (odd) {
                p->v[0] = (uint32_t)dsce_prev_at_w(w, 0, center + offset - 2);
                p->v[1] = (uint32_t)dsce_prev_at_w(w, 1, center + offset - 2);
                p->v[2] = (uint32_t)dsce_prev_at_w(w, bank, center + offset - 2);
            } else {
                p->v[0] = (uint32_t)dsce_prev_at_w(w, 1, center + offset - 2);
                p->v[1] = (uint32_t)dsce_prev_at_w(w, 0, center + offset - 1);
                p->v[2] = (uint32_t)dsce_prev_at_w(w, bank, center + offset - 1);
            }
        } else if (cfg->native_422 != 0) {
            if (odd) {
                p->v[0] = (uint32_t)dsce_prev_at_w(w, 0, center + offset - 2);
                p->v[1] = (uint32_t)dsce_prev_at_w(w, 1, center + offset - 2);
                p->v[2] = (uint32_t)dsce_prev_at_w(w, 2, center + offset - 2);
                p->v[3] = (uint32_t)dsce_prev_at_w(w, 3, center + offset - 2);
            } else {
                p->v[0] = (uint32_t)dsce_prev_at_w(w, 3, center + offset - 2);
                p->v[1] = (uint32_t)dsce_prev_at_w(w, 1, center + offset - 1);
                p->v[2] = (uint32_t)dsce_prev_at_w(w, 2, center + offset - 1);
                p->v[3] = (uint32_t)dsce_prev_at_w(w, 0, center + offset - 1);
            }
        } else {
            const int idx = center + (entry - DSCE_ICH_RES) - (DSCE_ICH_ABOVE / 2);
            p->v[0] = (uint32_t)dsce_prev_at_w(w, 0, idx);
            p->v[1] = (uint32_t)dsce_prev_at_w(w, 1, idx);
            p->v[2] = (uint32_t)dsce_prev_at_w(w, 2, idx);
        }
    } else {
        const int nc = w->s.numComponents;
        for (c = 0; c < 4; ++c) {
            if (c < nc)
                p->v[c] = (uint32_t)w->s.history_pixel[c][entry];
        }
    }
}

void dsce_subc_ich(bool enabled, bool query, const cfg_t* cfg, const work_t* request,
                   work_t* result)
{
    /* Preserve whole-struct copy semantics. */
    *result = *request;

    if (!enabled)
        return;

    if (!query) {
        /* Update path: dsce_ich_updateic_history (ICH_UPDATE) */
        if (request->x == 0) {
            int j;
            if (request->y == 0 || cfg->slice_width != cfg->pic_width) {
                for (j = 0; j < DSCE_ICH_SIZE; ++j)
                    result->s.history_valid[j] = 0;
            }
        } else {
            const bool flf = dsce_first_line(cfg, request);
            const int reserved = flf ? DSCE_ICH_SIZE : DSCE_ICH_RES;
            const int nc = result->s.numComponents;
            int i;

            for (i = 0; i < 3; ++i) {
                dsce_pixel_t pixel;
                int location;
                bool stop_search;
                int j;
                int k;

                for (k = 0; k < 4; ++k)
                    pixel.v[k] = 0u;
                {
                    int kk;
                    for (kk = 0; kk < 4; ++kk)
                        pixel.v[kk] = (uint32_t)dsce_curr_at_w(request, kk, request->x - 3 + i);
                }

                location = reserved - 1; /* If no match, delete LRU */
                stop_search = false;

                for (j = 0; j < DSCE_ICH_SIZE; ++j) {
                    if (j < reserved && !stop_search) {
                        bool equal_pixel = true;
                        int kk;
                        bool take_empty;
                        bool take_match;
                        for (kk = 0; kk < 4; ++kk) {
                            if (kk < nc &&
                                (uint32_t)result->s.history_pixel[kk][j] != pixel.v[kk]) {
                                equal_pixel = false;
                            }
                        }
                        take_empty = (result->s.history_valid[j] == 0);
                        take_match = equal_pixel && (request->s.ichSelected != 0);
                        if (take_empty || take_match) {
                            location = j;
                            stop_search = true;
                        }
                    }
                }

                if (location < 0) location = 0;
                if (location >= DSCE_ICH_SIZE) location = DSCE_ICH_SIZE - 1;

                for (k = 0; k < 4; ++k) {
                    if (k < nc) {
                        int jj;
                        for (jj = location; jj > 0; --jj)
                            result->s.history_pixel[k][jj] = result->s.history_pixel[k][jj - 1];
                        result->s.history_pixel[k][0] = (int)pixel.v[k];
                    }
                }
                result->s.history_valid[location] = 1;
                result->s.history_valid[0] = 1;
            }
        }
    } else {
        /* Query path: dsce_ich_is_orig_within_qerr (ICH_PIXEL_CHECK_QERR) */
        const int si = request->sample_index;
        int modified_qp;
        int minimum;
        int best;
        bool any_hit;
        dsce_pixel_t best_pixel;
        int nc;
        int j;
        int k;

        if (si >= 0 && si < 6)
            result->s.origWithinQerr[si] = 0;

        if (request->x == 0 && request->y == 0)
            return;

        if ((cfg->native_420 == 0 && request->y > 0) ||
            (cfg->native_420 != 0 && request->y > 1)) {
            for (j = DSCE_ICH_SIZE - DSCE_ICH_ABOVE; j < DSCE_ICH_SIZE; ++j)
                result->s.history_valid[j] = 1;
        }

        modified_qp = dsce_imin(2 * cfg->bits_per_component - 1,
                                request->s.primaryQp + 2);

        minimum = (int)(1u << 30);
        best = 0;
        any_hit = false;
        best_pixel.v[0] = 0u;
        best_pixel.v[1] = 0u;
        best_pixel.v[2] = 0u;
        best_pixel.v[3] = 0u;

        nc = (request->s.numComponents > 0) ? request->s.numComponents : 4;

        for (j = 0; j < DSCE_ICH_SIZE; ++j) {
            dsce_pixel_t candidate;
            bool acceptable;
            int cost;

            if (result->s.history_valid[j] == 0)
                continue;

            candidate.v[0] = 0u;
            candidate.v[1] = 0u;
            candidate.v[2] = 0u;
            candidate.v[3] = 0u;
            dsce_history_lookup(cfg, result, j, request->x, &candidate);

            acceptable = true;
            cost = 0;

            for (k = 0; k < 4; ++k) {
                if (k < nc) {
                    const int delta = dsce_iabs((int)candidate.v[k] -
                                                dsce_orig_at_w(request, k, request->x));
                    const int lvl = qlevel_of(cfg, &request->s, modified_qp, k);
                    const int max_err = (1 << lvl) / 2;
                    bool double_weight;
                    if (delta > max_err)
                        acceptable = false;

                    double_weight =
                        (cfg->native_422 != 0 && (k == 0 || k == 3)) ||
                        (cfg->native_422 == 0 && cfg->native_420 == 0 && k == 0);
                    if (double_weight)
                        cost += 2 * delta;
                    else
                        cost += delta;
                }
            }

            if (acceptable)
                any_hit = true;

            if (minimum > cost) {
                minimum = cost;
                best = j;
                best_pixel = candidate;
            }
        }

        if (any_hit) {
            if (si >= 0 && si < 6) {
                int c;
                result->s.origWithinQerr[si] = 1;
                result->s.ichLookup[si] = best;
                for (c = 0; c < 4; ++c)
                    result->s.ichPixels[si][c] = (int)best_pixel.v[c];
            }

            {
                const int units = request->s.unitsPerGroup;
                int u;
                for (u = 0; u < 4; ++u) {
                    if (u < units) {
                        const int c = request->s.unitCType[u];
                        if (c >= 0 && c < 4) {
                            int delta = dsce_iabs((int)best_pixel.v[c] -
                                                  dsce_orig_at_w(request, c, request->x));
                            if (cfg->full_ich_err_precision == 0) {
                                int shift = cfg->bits_per_component - 8;
                                if (shift < 0) shift = 0;
                                delta = delta >> shift;
                            }
                            result->s.maxIchError[u] =
                                dsce_imax(result->s.maxIchError[u], delta);
                        }
                    }
                }
            }
        }
    }
}
