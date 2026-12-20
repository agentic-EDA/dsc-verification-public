#pragma once

#include <stdbool.h>
#include <stdint.h>
typedef struct {
    bool rst_n, start_accepted, frame_done, output_fault;
    uint16_t frame_width, slice_width, frame_height, slice_height;
    bool input_full[2], output_ready[2], core_cfg_ready[2], core_start_ready[2],
         core_pixel_ready[2], core_done[2], core_chunk_valid[2], core_error[2];
    uint16_t input_index[2], input_y[2];
} SchedCIn;
enum SchedEncode { ENCODE_WAIT, ENCODE_BEGIN, ENCODE_SETUP, ENCODE_RUN, ENCODE_SEAL, ENCODE_FINISHED };
enum SchedCore { CORE_IDLE, CORE_CONFIG, CORE_START, CORE_RUN };
typedef struct {
    bool frame_active, fault, begin_band, seal_band, release_band, active_bank, half;
    int32_t encode;
    uint16_t index, y;
    int32_t core[2];
    bool cfg_valid[2], start_valid[2], read_valid[2];
    uint16_t address[2], pixel_x[2], pixel_y[2], chunk_index[2];
} SchedCPorts;
typedef struct {
    SchedCPorts q;
    bool complete[2];
    uint16_t next_index;
} SchedCState;
void dsce_subc_scheduler_observe(const SchedCState*, const SchedCIn*, SchedCPorts*);
void dsce_subc_scheduler_tick(SchedCState*, const SchedCIn*);
