#pragma once

#include <stdbool.h>
#include <stdint.h>
typedef struct {
    bool rst_n, clear, in_valid, write_chunk, seal, vbr, out_ready, chunk_ready;
    uint64_t in_data;
    uint32_t seal_bytes;
    uint16_t chunk_index, chunk_size, seal_chunks, cbr_chunk_size;
    uint8_t in_bytes;
} OutCIn;
typedef struct {
    bool in_ready, out_valid, chunk_valid, drained, fault;
    uint32_t written_bytes, high_watermark;
    uint16_t chunk_data;
    uint8_t out_data;
} OutCPorts;
typedef struct {
    uint32_t write, read, length, chunk_read, peak;
    uint16_t chunks;
    bool sealed, fault;
    unsigned capacity, height;
} OutCState;

typedef struct {
    const void *context;
    bool (*get)(const void*, unsigned);
} FlagReader;
typedef struct {
    void *context;
    void (*set)(void*, unsigned, bool);
} FlagWriter;

void dsce_subc_output_observe(const OutCState*, const OutCIn*, const uint8_t*, const uint16_t*, FlagReader, OutCPorts*);
void dsce_subc_output_tick(OutCState*, const OutCIn*, uint8_t*, uint16_t*, FlagReader, FlagWriter);
