#pragma once

#include "slang_abi.h"
#include <stdbool.h>
#include <stdint.h>
typedef struct {
    const cfg_t* config;
    bool rst_n, clear, push_valid, flush, out_ready;
    uint32_t max_size[4], push_length[4];
    uint64_t push_bits[4];
} MuxCIn;
typedef struct {
    bool push_ready, drained, quiescent, out_valid, fault;
    uint64_t word;
    uint8_t bytes;
    uint32_t byte_count, completed;
} MuxCPorts;
typedef struct {
    unsigned funnel[4];
    uint64_t held_word;
    unsigned active, accepted, completed, byte_count, held_bits;
    int phase;
    bool fault;
} MuxCState;
enum { MUX_WAIT, MUX_CHECK, MUX_SEND };
typedef struct {
    const void* state;
    unsigned (*bit_count)(const void*, unsigned);
    bool (*bit_at)(const void*, unsigned, unsigned);
    unsigned (*length_count)(const void*, unsigned);
    uint8_t (*first_length)(const void*, unsigned);
} MuxQueues;
typedef struct {
    void* state;
    void (*clear)(void*, unsigned);
    void (*push_bit)(void*, unsigned, bool);
    void (*pop_bit)(void*, unsigned);
    void (*push_length)(void*, unsigned, uint8_t);
    void (*pop_length)(void*, unsigned);
} MuxQueueWrites;
void dsce_subc_mux_observe(const MuxCState*, const MuxCIn*, const MuxQueues*, MuxCPorts*);
void dsce_subc_mux_tick(MuxCState*, const MuxCIn*, const MuxQueues*, const MuxQueueWrites*);
