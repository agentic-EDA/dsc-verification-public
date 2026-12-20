#pragma once

#include "slang_abi.h"
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    bool rst_n, clear, commit, advance;
    const cfg_t* cfg;
    unsigned commit_base, commit_count;
    int read_base, bp_base;
    uint32_t commit_samples[3][4];
} LineCIn;
typedef struct {
    uint32_t current[4][32], previous[5][32], block_prediction[5][32];
} LineCPorts;
typedef struct {
    bool previous_valid[5];
    unsigned row, capacity, width;
} LineCState;

typedef struct {
    const void *context;
    bool (*get)(const void*, unsigned);
} FlagReader;
typedef struct {
    void *context;
    void (*set)(void*, unsigned, bool);
} FlagWriter;

void dsce_subc_line_observe(const LineCState*, const LineCIn*, const void* current, FlagReader current_valid,
                           const uint16_t* const previous[5], LineCPorts*);
void dsce_subc_line_tick(LineCState*, const LineCIn*, void* current, FlagWriter current_valid,
                        uint16_t* const previous[5], uint16_t* const pending[5]);
