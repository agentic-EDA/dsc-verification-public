#include "storage_abi.h"
#include <string.h>

#define PIXEL_MAX_WIDTH 512u
#define PIXEL_CHANNELS 4u
#define PIXEL_WINDOW_TAPS 32u

static unsigned pixel_capacity(const PixelCState *s) {
    unsigned cap = s->capacity;
    if (cap == 0u) {
        cap = 1u;
    }
    if (cap > PIXEL_MAX_WIDTH) {
        cap = PIXEL_MAX_WIDTH;
    }
    return cap;
}

static bool pixel_ready(const PixelCState *s, const PixelCIn *in) {
    return ((unsigned)s->written_rows < (unsigned)in->slice_height) &&
           !s->full[s->write_bank] &&
           (in->line_width != 0u) &&
           ((unsigned)in->line_width <= PIXEL_MAX_WIDTH);
}

void dsce_subc_pixels_observe(const PixelCState *s, const PixelCIn *in,
                              const uint16_t * const banks[2], PixelCOut *out) {
    unsigned c, i;

    out->in_ready = pixel_ready(s, in);
    out->line_full = s->full[s->read_bank];
    out->line_index = s->line_idx;

    for (c = 0; c < PIXEL_CHANNELS; ++c) {
        for (i = 0; i < PIXEL_WINDOW_TAPS; ++i) {
            out->window[c][i] = 0u;
        }
    }

    if (!s->full[s->read_bank]) {
        return;
    }

    {
        const uint16_t *bank = banks[s->read_bank];
        const int32_t width_i = (int32_t)in->line_width;
        const int32_t max_i = (int32_t)PIXEL_MAX_WIDTH;
        unsigned cap = pixel_capacity(s);

        for (c = 0; c < PIXEL_CHANNELS; ++c) {
            for (i = 0; i < PIXEL_WINDOW_TAPS; ++i) {
                int32_t address = in->read_base + (int32_t)i;
                if (address >= width_i) {
                    address = width_i - 1;
                }
                if (address >= 0 && address < max_i &&
                    (unsigned)address < cap && bank != NULL) {
                    out->window[c][i] =
                        (uint32_t)bank[(unsigned)address * PIXEL_CHANNELS + c];
                } else {
                    out->window[c][i] = 0u;
                }
            }
        }
    }
}

void dsce_subc_pixels_tick(PixelCState *s, const PixelCIn *in,
                           uint16_t * const banks[2]) {
    if (!in->rst_n || in->clear) {
        s->full[0] = false;
        s->full[1] = false;
        s->write_bank = 0u;
        s->read_bank = 0u;
        s->fill = 0u;
        s->written_rows = 0u;
        s->line_idx = 0u;
        return;
    }

    {
        const bool release_now = in->release && s->full[s->read_bank];
        const bool ready_old = pixel_ready(s, in);
        const bool write_now = in->in_valid && ready_old;

        if (release_now) {
            s->full[s->read_bank] = false;
            s->read_bank ^= 1u;
            s->line_idx = (uint16_t)(s->line_idx + 1u);
        }

        if (write_now) {
            uint16_t *bank = banks[s->write_bank];
            unsigned cap = pixel_capacity(s);

            if ((unsigned)s->fill < cap && bank != NULL) {
                unsigned c;
                for (c = 0; c < PIXEL_CHANNELS; ++c) {
                    bank[(unsigned)s->fill * PIXEL_CHANNELS + c] =
                        (uint16_t)(in->samples[c] & 0xFFFFu);
                }
            }
            {
                uint32_t next = s->fill + 1u;
                if (next == (uint32_t)in->line_width) {
                    s->full[s->write_bank] = true;
                    s->write_bank ^= 1u;
                    s->fill = 0u;
                    s->written_rows = (uint16_t)(s->written_rows + 1u);
                } else {
                    s->fill = next;
                }
            }
        }
    }
}
