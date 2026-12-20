#include "storage_abi.h"
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

static uint64_t dsce_band_sel_read(const BandCState *st, const BandCIn *in,
                                   const uint64_t * const memory[2],
                                   unsigned p) {
    uint64_t value = 0;
    unsigned bank = in->read_bank[p] ? 1u : 0u;
    if (in->read_valid[p] && st->full[bank] &&
        (unsigned)in->read_address[p] < st->capacity) {
        const uint64_t *mem = memory[bank];
        if (mem != NULL) {
            value = mem[(size_t)in->read_address[p]];
        }
    }
    return value;
}

void dsce_subc_band_observe(const BandCState *st, const BandCIn *in,
                            const uint64_t * const memory[2], BandCOut *out) {
    unsigned wb = st->write_bank;
    bool not_full = !st->full[wb];
    bool room = (unsigned)st->row < (unsigned)in->frame_height;
    out->in_ready = room && not_full;

    for (unsigned b = 0; b < 2u; ++b) {
        out->full[b] = st->full[b];
        out->index[b] = st->index[b];
        out->y[b] = st->y[b];
    }

    for (unsigned p = 0; p < 2u; ++p) {
        out->read_data[p] = dsce_band_sel_read(st, in, memory, p);
    }
}

void dsce_subc_band_tick(BandCState *st, const BandCIn *in,
                         uint64_t * const memory[2]) {
    if (!in->rst_n || in->clear) {
        for (unsigned b = 0; b < 2u; ++b) {
            st->full[b] = false;
            st->index[b] = 0;
            st->y[b] = 0;
        }
        st->write_bank = 0;
        st->address = 0;
        st->column = 0;
        st->row = 0;
        st->band_row = 0;
        st->band_index = 0;
        st->band_y = 0;
        return;
    }

    {
        unsigned wb = st->write_bank;
        bool not_full = !st->full[wb];
        bool room = (unsigned)st->row < (unsigned)in->frame_height;
        bool in_ready = room && not_full;
        bool push = in->in_valid && in_ready;

        if (in->release_valid) {
            unsigned rb = in->release_bank ? 1u : 0u;
            st->full[rb] = false;
        }

        if (push) {
            if (st->address < st->capacity) {
                uint64_t *mem = memory[wb];
                if (mem != NULL) {
                    mem[(size_t)st->address] = in->in_data;
                }
            }

            st->address = st->address + 1u;

            if ((unsigned)st->column + 1u == (unsigned)in->frame_width) {
                st->column = 0;
                st->row = st->row + 1u;

                if ((unsigned)st->band_row + 1u == (unsigned)in->band_height) {
                    st->full[wb] = true;
                    st->index[wb] = (uint16_t)st->band_index;
                    st->y[wb] = (uint16_t)((unsigned)st->row - (unsigned)in->band_height);
                    st->write_bank = st->write_bank ? 0u : 1u;
                    st->address = 0;
                    st->band_row = 0;
                    st->band_index = (unsigned)(uint16_t)(st->band_index + 1u);
                    st->band_y = (unsigned)(uint16_t)(st->band_index);
                } else {
                    st->band_row = (unsigned)(uint16_t)(st->band_row + 1u);
                }
            } else {
                st->column = (unsigned)(uint16_t)(st->column + 1u);
            }
        }
    }
}
