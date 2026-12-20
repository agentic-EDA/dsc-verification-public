#pragma once

#include "slang_abi.h"
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    bool rst_n, allow_config, cfg_valid, pps_ready;
    cfg_t payload;
} CfgCIn;
typedef struct {
    bool cfg_ready, configured, fault, pps_valid;
    uint8_t pps_data;
    cfg_t cfg;
} CfgCOut;
typedef struct {
    CfgCOut port;
    uint8_t pps[128];
    unsigned position;
} CfgCState;
bool dsce_subc_cfg_legal(const cfg_t*, int max_width, int max_height, int capacity);
void dsce_subc_cfg_observe(const CfgCState*, const CfgCIn*, CfgCOut*);
void dsce_subc_cfg_tick(CfgCState*, const CfgCIn*, int max_width, int max_height, int capacity);
void serialize_project_pps(const cfg_t*, uint8_t*);
