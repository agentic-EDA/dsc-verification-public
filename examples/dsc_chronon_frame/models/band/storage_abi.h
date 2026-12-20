#pragma once

#include <stdbool.h>
#include <stdint.h>
typedef struct {
    bool rst_n, clear, in_valid, release_valid, release_bank;
    uint16_t frame_width, frame_height, band_height;
    uint64_t in_data;
    bool read_valid[2], read_bank[2];
    uint16_t read_address[2];
} BandCIn;
typedef struct {
    bool in_ready, full[2];
    uint16_t index[2], y[2];
    uint64_t read_data[2];
} BandCOut;
typedef struct {
    bool full[2];
    uint16_t index[2], y[2];
    unsigned write_bank, address, column, row, band_row, band_index, band_y;
    unsigned capacity;
} BandCState;
void dsce_subc_band_observe(const BandCState*, const BandCIn*, const uint64_t* const memory[2], BandCOut*);
void dsce_subc_band_tick(BandCState*, const BandCIn*, uint64_t* const memory[2]);
