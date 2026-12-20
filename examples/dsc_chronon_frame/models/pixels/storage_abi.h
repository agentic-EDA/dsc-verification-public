#pragma once

#include <stdbool.h>
#include <stdint.h>
typedef struct {
    bool rst_n, clear, release, in_valid;
    uint16_t line_width, slice_height;
    uint32_t samples[4];
    int32_t read_base;
} PixelCIn;
typedef struct {
    bool in_ready, line_full;
    uint16_t line_index;
    uint32_t window[4][32];
} PixelCOut;
typedef struct {
    bool full[2];
    unsigned write_bank, read_bank, fill;
    uint16_t written_rows, line_idx;
    unsigned capacity;
} PixelCState;
void dsce_subc_pixels_observe(const PixelCState*, const PixelCIn*, const uint16_t* const banks[2], PixelCOut*);
void dsce_subc_pixels_tick(PixelCState*, const PixelCIn*, uint16_t* const banks[2]);
