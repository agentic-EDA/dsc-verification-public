#include <stdbool.h>
#include <stdint.h>
#include "storage_abi.h"

/*
 * DSC frame top scheduler translation unit.
 *
 * Ports the checked FrameScheduler algorithm to pure C11.
 * The caller owns all memory and supplies register state; there are no
 * static globals for instance state and no allocation.
 */

typedef struct {
    uint16_t address;
    uint16_t pixel_x;
    uint16_t pixel_y;
    uint16_t chunk_index;
} SchedLaneStart;

static SchedLaneStart dsce_lane_start(bool half, int core, uint16_t slice_width)
{
    /* base = (half*2 + core); address = base * slice_width */
    uint16_t base = (uint16_t)((half ? 2u : 0u) + (unsigned)core);
    SchedLaneStart s;
    s.address = (uint16_t)((uint16_t)(base * slice_width));
    s.pixel_x = 0;
    s.pixel_y = 0;
    s.chunk_index = 0;
    return s;
}

void dsce_subc_scheduler_observe(const SchedCState *st, const SchedCIn *in, SchedCPorts *o)
{
    const SchedCPorts *q = &st->q;
    int i;
    (void)in;

    *o = *q;

    /* Default all edges / valids to deasserted, then derive from old state. */
    o->begin_band = false;
    o->seal_band = false;
    o->release_band = false;
    for (i = 0; i < 2; ++i) {
        o->cfg_valid[i] = false;
        o->start_valid[i] = false;
        o->read_valid[i] = false;
        o->core[i] = q->core[i];
        o->address[i] = q->address[i];
        o->pixel_x[i] = q->pixel_x[i];
        o->pixel_y[i] = q->pixel_y[i];
        o->chunk_index[i] = q->chunk_index[i];
    }

    o->frame_active = q->frame_active;
    o->fault = q->fault;
    o->encode = q->encode;
    o->active_bank = q->active_bank;
    o->half = q->half;
    o->index = q->index;
    o->y = q->y;

    if (q->frame_active && q->encode == (int32_t)ENCODE_BEGIN) {
        o->begin_band = true;
    }
    if (q->frame_active && q->encode == (int32_t)ENCODE_SEAL) {
        o->seal_band = true;
        o->release_band = true;
    }

    if (q->frame_active) {
        for (i = 0; i < 2; ++i) {
            switch (q->core[i]) {
                case CORE_CONFIG:
                    o->cfg_valid[i] = true;
                    break;
                case CORE_START:
                    o->start_valid[i] = true;
                    break;
                case CORE_RUN:
                    if (q->pixel_y[i] < in->slice_height) {
                        o->read_valid[i] = true;
                    }
                    break;
                default:
                    break;
            }
        }
    }
}

void dsce_subc_scheduler_tick(SchedCState *st, const SchedCIn *in)
{
    int i;

    if (!in->rst_n) {
        SchedCPorts zero;
        /* Zero-initialize the whole port bundle via aggregate assignment. */
        SchedCPorts init = {0};
        init.encode = (int32_t)ENCODE_WAIT;
        init.core[0] = CORE_IDLE;
        init.core[1] = CORE_IDLE;
        st->q = init;
        (void)zero;
        st->complete[0] = false;
        st->complete[1] = false;
        st->next_index = 0;
        return;
    }

    SchedCPorts cur = st->q;
    SchedCPorts nx = st->q;
    bool complete_nx[2];
    uint16_t next_index_nx;
    bool old_active;

    complete_nx[0] = st->complete[0];
    complete_nx[1] = st->complete[1];
    next_index_nx = st->next_index;

    old_active = cur.frame_active;

    if (in->start_accepted) {
        SchedCPorts fresh = {0};
        fresh.frame_active = true;
        fresh.fault = false;
        fresh.encode = (int32_t)ENCODE_WAIT;
        fresh.index = 0;
        fresh.y = 0;
        fresh.active_bank = false;
        fresh.half = false;
        fresh.begin_band = false;
        fresh.seal_band = false;
        fresh.release_band = false;
        for (i = 0; i < 2; ++i) {
            fresh.core[i] = CORE_IDLE;
            fresh.cfg_valid[i] = false;
            fresh.start_valid[i] = false;
            fresh.read_valid[i] = false;
            fresh.address[i] = 0;
            fresh.pixel_x[i] = 0;
            fresh.pixel_y[i] = 0;
            fresh.chunk_index[i] = 0;
        }
        nx = fresh;
        complete_nx[0] = false;
        complete_nx[1] = false;
        next_index_nx = 0;
    } else if (old_active) {
        bool fault = cur.fault || in->output_fault;
        for (i = 0; i < 2; ++i) {
            if (in->core_error[i]) fault = true;
        }
        nx.fault = fault;
        if (in->frame_done) {
            nx.frame_active = false;
        }

        for (i = 0; i < 2; ++i) {
            int32_t phase = cur.core[i];
            if (phase == (int32_t)CORE_CONFIG && in->core_cfg_ready[i]) {
                phase = (int32_t)CORE_START;
            } else if (phase == (int32_t)CORE_START && in->core_start_ready[i]) {
                phase = (int32_t)CORE_RUN;
            } else if (phase == (int32_t)CORE_RUN && in->core_done[i]) {
                phase = (int32_t)CORE_IDLE;
                complete_nx[i] = true;
            }
            nx.core[i] = phase;

            uint16_t px = cur.pixel_x[i];
            uint16_t py = cur.pixel_y[i];
            uint16_t addr = cur.address[i];
            bool rd = (cur.core[i] == (int32_t)CORE_RUN) && (py < in->slice_height);
            if (rd && in->core_pixel_ready[i]) {
                if ((uint16_t)(px + 1u) == in->slice_width) {
                    px = 0;
                    py = (uint16_t)(py + 1u);
                    addr = (uint16_t)((uint16_t)(addr + in->frame_width) - in->slice_width + 1u);
                } else {
                    px = (uint16_t)(px + 1u);
                    addr = (uint16_t)(addr + 1u);
                }
            }
            nx.pixel_x[i] = px;
            nx.pixel_y[i] = py;
            nx.address[i] = addr;

            if (in->core_chunk_valid[i]) {
                nx.chunk_index[i] = (uint16_t)(cur.chunk_index[i] + 1u);
            }
        }

        int32_t enc = cur.encode;
        switch (cur.encode) {
            case ENCODE_WAIT: {
                uint16_t idx = next_index_nx;
                uint16_t bank = (uint16_t)(idx & 1u);
                bool bank_full = in->input_full[bank];
                bool tag_match = (in->input_index[bank] == idx);
                bool out_free = !in->output_ready[bank];
                if (bank_full && tag_match && out_free) {
                    nx.active_bank = (bank != 0);
                    nx.index = idx;
                    nx.y = in->input_y[bank];
                    nx.half = false;
                    enc = (int32_t)ENCODE_BEGIN;
                }
                break;
            }
            case ENCODE_BEGIN:
                enc = (int32_t)ENCODE_SETUP;
                break;
            case ENCODE_SETUP: {
                for (i = 0; i < 2; ++i) {
                    SchedLaneStart s = dsce_lane_start(nx.half, i, in->slice_width);
                    nx.core[i] = (int32_t)CORE_CONFIG;
                    nx.pixel_x[i] = s.pixel_x;
                    nx.pixel_y[i] = s.pixel_y;
                    nx.chunk_index[i] = s.chunk_index;
                    nx.address[i] = s.address;
                    complete_nx[i] = false;
                }
                enc = (int32_t)ENCODE_RUN;
                break;
            }
            case ENCODE_RUN: {
                if (st->complete[0] && st->complete[1]) {
                    if (!cur.half) {
                        nx.half = true;
                        enc = (int32_t)ENCODE_SETUP;
                    } else {
                        enc = (int32_t)ENCODE_SEAL;
                    }
                }
                break;
            }
            case ENCODE_SEAL: {
                next_index_nx = (uint16_t)(next_index_nx + 1u);
                uint32_t band_end = (uint32_t)cur.y + (uint32_t)in->slice_height;
                if (band_end >= (uint32_t)in->frame_height) {
                    enc = (int32_t)ENCODE_FINISHED;
                } else {
                    enc = (int32_t)ENCODE_WAIT;
                }
                break;
            }
            case ENCODE_FINISHED:
                enc = (int32_t)ENCODE_FINISHED;
                break;
            default:
                break;
        }
        nx.encode = enc;
    }

    st->q = nx;
    st->complete[0] = complete_nx[0];
    st->complete[1] = complete_nx[1];
    st->next_index = next_index_nx;
}
