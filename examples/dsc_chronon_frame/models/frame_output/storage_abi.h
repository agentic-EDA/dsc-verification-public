#pragma once

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    const void *context;
    bool (*get)(const void*, unsigned);
} FlagReader;
typedef struct {
    void *context;
    void (*set)(void*, unsigned, bool);
} FlagWriter;

typedef struct {
    bool rst_n, clear, begin_band, begin_bank, seal_band, seal_bank, out_ready, chunk_ready;
    uint16_t frame_height, slice_height, begin_index, begin_y;
    bool write_valid[2], write_bank[2], write_half[2], chunk_write[2];
    uint8_t write_data[2];
    uint16_t chunk_index[2], chunk_size[2];
} FrameOutCIn;
typedef struct {
    bool write_ready[2], band_ready[2];
    bool out_valid, chunk_valid, band_done, band_done_bank, frame_done, fault;
    uint32_t out_data;
    uint8_t out_keep;
    uint16_t chunk_bytes;
} FrameOutCPorts;
typedef struct {
    const uint8_t* bytes;
    const uint16_t* chunks;
    FlagReader seen;
    unsigned written, chunk_count, chunk_sum;
    bool fault;
} FrameOutSlot;
typedef struct {
    uint8_t* bytes;
    uint16_t* chunks;
    FlagWriter seen;
} FrameOutSlotWrite;
typedef struct {
    FrameOutSlot banks[2][4];
    unsigned max_height, max_chunk, capacity;
    bool ready[2];
    uint16_t index[2], y[2];
    bool read_bank, controller_fault, metadata_sent;
    unsigned next_index, row, column, chunk_pos, payload_pos[4];
} FrameOutCState;
void dsce_subc_frame_output_observe(const FrameOutCState*, const FrameOutCIn*, FrameOutCPorts*);
void dsce_subc_frame_output_tick(FrameOutCState*, const FrameOutCIn*, const FrameOutSlotWrite bank_writes[2][4]);
