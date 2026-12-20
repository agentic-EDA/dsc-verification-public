#include "pqr_bindings.h"
#include <string.h>
#include <stdint.h>
#include <stdbool.h>

#define DSCE_BP_MAX_WIDTH 512
#define DSCE_BP_GROUPS ((DSCE_BP_MAX_WIDTH + 2) / 3)

static int dsce_bp_iabs(int v) { return v < 0 ? -v : v; }

static int dsce_bp_imin(int a, int b) { return a < b ? a : b; }

void dsce_subc_bp(bool rst_n, bool clear, bool clear_line, bool enable, uint8_t old_prediction, const cfg_t* cfg, const work_t* request, work_t* result, uint8_t* decision, uint8_t* flags) {
    (void)old_prediction;
    work_t res;
    uint8_t sel = 0;
    uint8_t fl = 0;
    int decision_index;
    bool update = false;
    int last_component;

    memcpy(&res, request, sizeof(res));
    last_component = (cfg->native_420 != 0) ? 1 : (request->s.numComponents - 1);

    if (enable) {
        if (request->x == 0) {
            int i, j, v;
            res.s.bpCount = 0;
            res.s.lastEdgeCount = 10;
            for (i = 0; i < 4; ++i) {
                for (j = 0; j < 3; ++j) {
                    for (v = 0; v < 13; ++v) {
                        res.s.lastErr[i][j][v] = 0;
                    }
                }
            }
        }
        res.s.edgeDetected = 0;
        {
            int c;
            for (c = 0; c < 4; ++c) {
                if (c <= last_component) {
                    int difference;
                    int current = prev_at(&request->m, c, request->x, request->base);
                    int previous;
                    int v;
                    if (request->x > 0) {
                        previous = prev_at(&request->m, c, request->x - 1, request->base);
                    } else {
                        previous = 1 << (request->s.cpntBitDepth[c] - 1);
                    }
                    difference = current - previous;
                    if (dsce_bp_iabs(difference) > (32 << (cfg->bits_per_component - 8))) {
                        res.s.edgeDetected = 1;
                    }
                    for (v = 0; v < 13; ++v) {
                        int predicted;
                        if ((request->x % 3) == 0) {
                            res.s.predErr[c][v] = 0;
                        }
                        current = prev_at(&request->m, c, request->x, request->base);
                        if (request->x > v) {
                            predicted = prev_at(&request->m, c, request->x - 1 - v, request->base);
                        } else {
                            predicted = 1 << (request->s.cpntBitDepth[c] - 1);
                        }
                        difference = dsce_bp_iabs(current - predicted);
                        res.s.predErr[c][v] = res.s.predErr[c][v] +
                            dsce_bp_imin(difference >> (request->s.cpntBitDepth[c] - 7), 63);
                        if ((request->x % 3) == 2) {
                            res.s.lastErr[c][(request->x / 3) % 3][v] = res.s.predErr[c][v];
                        }
                    }
                }
            }
        }
        res.s.lastEdgeCount = (res.s.edgeDetected != 0) ? 0 : (res.s.lastEdgeCount + 1);
        decision_index = request->x / 3;
        if (update) { /* inaccessible */ }
        if ((request->x % 3) == 2) {
            int costs[13];
            int cost;
            int v;
            int minimum;
            int best;
            for (v = 0; v < 13; ++v) {
                int b;
                cost = 0;
                for (b = 0; b < 3; ++b) {
                    int subcost = 0;
                    int c;
                    for (c = 0; c < 4; ++c) {
                        if (c < request->s.numComponents) {
                            subcost += res.s.lastErr[c][b][v];
                        }
                    }
                    cost += dsce_bp_imin(511, subcost);
                }
                costs[v] = cost >> 3;
            }
            minimum = costs[0];
            best = 0;
            for (v = 2; v <= 9; ++v) {
                if (minimum > costs[v]) {
                    minimum = costs[v];
                    best = v + 2;
                }
            }
            if (cfg->block_pred_enable != 0 && request->x >= 9) {
                res.s.bpCount = (best > 2) ? (res.s.bpCount + 1) : 0;
            }
            sel = (uint8_t)(((res.s.bpCount >= 3) && (res.s.lastEdgeCount < 3)) ? best : 0);
            update = true;
            res.m.pred_sel = (int)sel;
        }
    }

    decision_index = request->x / 3;
    if (!rst_n || clear) {
        *decision = 0;
        fl |= 1;
        fl |= 2;
    } else if (clear_line) {
        fl |= 1;
    } else if (enable) {
        if (update) {
            *decision = sel;
            fl |= 8;
        }
        if ((update || ((request->x + 1) == request->s.sliceWidth)) && decision_index < DSCE_BP_GROUPS) {
            fl |= 4;
        }
    }

    (void)decision_index;
    memcpy(result, &res, sizeof(res));
    *flags = fl;
}

void BlockPrediction_tick(bool rst_n, bool clear, bool clear_line, bool enable, const cfg_t* cfg, const work_t* request, work_t* result, uint8_t* decision, uint8_t* flags) {
    dsce_subc_bp(rst_n, clear, clear_line, enable, 0, cfg, request, result, decision, flags);
}

uint8_t BlockPrediction_prediction(unsigned group) {
    (void)group;
    return 0;
}

bool BlockPrediction_valid(unsigned group) {
    (void)group;
    return false;
}
