#pragma once

#include "slang_abi.h"
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    unsigned __int128 bits[4];
    uint32_t length[4];
} DscCodeC;
typedef struct {
    work_t work;
    DscCodeC code;
} DscEntropyC;
void dsc_datapath_entropy(bool enable, bool start, bool ich, const cfg_t*, const work_t*, DscEntropyC*);
bool dsc_datapath_choose(const cfg_t*, const work_t*);
void dsce_subc_datapath_init(const cfg_t*, state_t*);
void dsce_subc_datapath_prepare(const cfg_t*, const work_t*, const window_t*, int x, int y, work_t*);
void dsce_subc_datapath_start(const cfg_t*, const work_t*, int group_x, DscEntropyC*);
void dsce_subc_datapath_remaining(const cfg_t*, const work_t*, const DscCodeC*, DscEntropyC*);
void dsce_subc_datapath_pixel(const cfg_t*, uint32_t sample[4]);
