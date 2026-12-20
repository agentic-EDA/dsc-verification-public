#include "slang_abi.h"

static int mini(int a, int b) { return a < b ? a : b; }
static int maxi(int a, int b) { return a > b ? a : b; }
static int clampi(int x, int lo, int hi) { return maxi(lo, mini(hi, x)); }
static int abs_i(int x) { return x < 0 ? -x : x; }

static int prev_at(const window_t* w, int bank, int position, int base) {
    return w->prev[bank][clampi(position - base + 16, 0, 31)];
}

static int curr_at(const window_t* w, int component, int position, int base) {
    return w->curr[component][clampi(position - base + 16, 0, 31)];
}

static int orig_at(const window_t* w, int component, int position, int base) {
    return w->orig[component][clampi(position - base, 0, 31)];
}

/* The last three QPs use a steep luma ramp and saturated chroma.
 * Below the knee, adjacent QPs share a level. QP zero is lossless. */
static int dsc_base_level(int depth, int qp, int luma) {
    if (depth < 8 || depth > 16 || depth % 2 != 0) return 0;
    if (qp <= 0 || qp >= 2 * depth) return 0;
    if (qp >= 2 * depth - 3) return luma ? qp - depth : depth;
    return luma ? (qp - 1) / 2 : 1 + qp / 2;
}

static int qlevel_of(const cfg_t* cfg, const state_t* s, int qp, int component) {
    const int luma = component % 3 == 0 || (cfg->native_420 && component == 1);
    const int level = dsc_base_level(cfg->bits_per_component, qp, luma);
    const int equal_depth = s->cpntBitDepth[0] == s->cpntBitDepth[1];
    return level - (!luma && equal_depth && level > 0);
}

static int quantize(int error, int level) {
    const int offset = level == 0 ? 0 : (1 << (level - 1)) - 1;
    return error > 0 ? (error + offset) >> level : -((offset - error) >> level);
}
