#include "storage_abi.h"
#include <string.h>

#define FO_MAX_BAND_HEIGHT 24u
#define FO_MAX_CHUNK_BYTES 1024u
#define FO_SLICE_BYTES (FO_MAX_BAND_HEIGHT * FO_MAX_CHUNK_BYTES)

static unsigned fo_min_u(unsigned a, unsigned b) { return a < b ? a : b; }

/* Set/clear a seen flag through the FlagWriter interface. */
static void fo_seen_set(const FlagWriter* w, unsigned index, bool value)
{
    if (w->set != NULL) {
        w->set(w->context, index, value);
    }
}

/* Read a seen flag through the FlagReader interface (false when unavailable). */
static bool fo_seen_get(const FlagReader* r, unsigned index)
{
    if (r->get != NULL) {
        return r->get(r->context, index);
    }
    return false;
}

/* Clear all seen flags of a read slot via its FlagReader interface. */
static void fo_clear_seen_reader(const FrameOutSlot* slot, unsigned max_height)
{
    unsigned r;
    if (slot->seen.get != NULL) {
        for (r = 0; r < max_height && r < 32u; ++r) {
            (void)slot->seen.get(slot->seen.context, r);
        }
    }
}

/* Clear all seen flags of a write slot via its FlagWriter interface. */
static void fo_clear_seen_writer(const FrameOutSlotWrite* slot, unsigned max_height)
{
    unsigned r;
    for (r = 0; r < max_height && r < 32u; ++r) {
        fo_seen_set(&slot->seen, r, false);
    }
}

/* Assemble up to four payload bytes for the current output beat. */
static void fo_assemble_payload(const FrameOutSlot* slot, unsigned payload_position,
                                unsigned chunk_pos, unsigned cur_chunk,
                                uint32_t* data, uint8_t* keep, bool* valid)
{
    unsigned take, i;
    *data = 0u;
    *keep = 0u;
    *valid = false;
    if (chunk_pos >= cur_chunk) {
        return;
    }
    take = cur_chunk - chunk_pos;
    if (take > 4u) {
        take = 4u;
    }
    *valid = true;
    for (i = 0; i < take; ++i) {
        unsigned src = payload_position + i;
        unsigned shift = 24u - 8u * i;
        if (slot->bytes != NULL) {
            *data |= (uint32_t)slot->bytes[src] << shift;
        }
        *keep = (uint8_t)(*keep | (uint8_t)(1u << (3u - i)));
    }
}

/* Read the chunk size for the current read slot, for the given read row. */
static unsigned fo_cur_chunk(const FrameOutCState* s, unsigned rb, unsigned col_idx)
{
    if (rb < 2u && col_idx < 4u) {
        const FrameOutSlot* slot = &s->banks[rb][col_idx];
        if (slot->chunks != NULL && s->row < s->max_height) {
            return (unsigned)slot->chunks[s->row];
        }
    }
    return 0u;
}

void dsce_subc_frame_output_observe(const FrameOutCState* s, const FrameOutCIn* in, FrameOutCPorts* p)
{
    unsigned b, c, core;
    bool storage_fault = false;
    bool global_fault;
    unsigned rb, col_idx, cur_chunk;

    memset(p, 0, sizeof(*p));

    for (b = 0; b < 2u; ++b) {
        for (c = 0; c < 4u; ++c) {
            if (s->banks[b][c].fault) {
                storage_fault = true;
            }
        }
    }
    global_fault = s->controller_fault || storage_fault;
    p->fault = global_fault;

    for (core = 0; core < 2u; ++core) {
        unsigned wb = in->write_bank[core] ? 1u : 0u;
        unsigned col = (in->write_half[core] ? 2u : 0u) + core;
        const FrameOutSlot* slot = &s->banks[wb][col];
        bool room = slot->written < s->capacity;
        p->write_ready[core] = (!global_fault) && (!s->ready[wb]) && room;
    }

    p->band_ready[0] = s->ready[0];
    p->band_ready[1] = s->ready[1];

    p->out_data = 0u;
    p->out_keep = 0u;
    p->out_valid = false;
    p->chunk_valid = false;
    p->chunk_bytes = 0u;
    p->band_done = false;
    p->band_done_bank = s->read_bank;
    p->frame_done = false;

    rb = s->read_bank ? 1u : 0u;
    if (!(s->ready[rb] && ((unsigned)s->index[rb] == s->next_index))) {
        return;
    }

    col_idx = (s->column < 4u) ? s->column : 0u;
    cur_chunk = fo_cur_chunk(s, rb, col_idx);

    p->chunk_bytes = (uint16_t)cur_chunk;
    p->chunk_valid = !s->metadata_sent;

    {
        uint32_t data = 0u;
        uint8_t keep = 0u;
        bool pay_valid = false;
        fo_assemble_payload(&s->banks[rb][col_idx], s->payload_pos[col_idx],
                            s->chunk_pos, cur_chunk, &data, &keep, &pay_valid);
        p->out_data = data;
        p->out_keep = keep;
        p->out_valid = pay_valid;
    }

    {
        bool meta_acc = p->chunk_valid && in->chunk_ready;
        bool meta_ok = s->metadata_sent || meta_acc;
        bool pay_acc = p->out_valid && in->out_ready;
        unsigned take = 0u;
        unsigned new_pos;
        bool advance;
        bool band_done;

        if (pay_acc) {
            take = cur_chunk - s->chunk_pos;
            if (take > 4u) {
                take = 4u;
            }
        }
        new_pos = s->chunk_pos + take;

        advance = meta_ok &&
                  (s->chunk_pos >= cur_chunk ||
                   (pay_acc && new_pos >= cur_chunk));

        band_done = advance && (col_idx == 3u) &&
                    (((unsigned)s->row + 1u) == (unsigned)in->slice_height);

        p->band_done = band_done;
        p->band_done_bank = s->read_bank;
        p->frame_done = band_done &&
                        (((unsigned)s->y[rb] + (unsigned)in->slice_height) ==
                         (unsigned)in->frame_height);
    }
}

void dsce_subc_frame_output_tick(FrameOutCState* s, const FrameOutCIn* in,
                                 const FrameOutSlotWrite bank_writes[2][4])
{
    unsigned b, c;
    FrameOutCPorts snap;

    if (!in->rst_n || in->clear) {
        for (b = 0; b < 2u; ++b) {
            for (c = 0; c < 4u; ++c) {
                FrameOutSlot* slot = &s->banks[b][c];
                slot->written = 0u;
                slot->chunk_count = 0u;
                slot->chunk_sum = 0u;
                slot->fault = false;
                fo_clear_seen_reader(slot, s->max_height);
            }
        }
        s->ready[0] = false;
        s->ready[1] = false;
        s->index[0] = 0u;
        s->index[1] = 0u;
        s->y[0] = 0u;
        s->y[1] = 0u;
        s->read_bank = false;
        s->controller_fault = false;
        s->metadata_sent = false;
        s->next_index = 0u;
        s->row = 0u;
        s->column = 0u;
        s->chunk_pos = 0u;
        s->payload_pos[0] = 0u;
        s->payload_pos[1] = 0u;
        s->payload_pos[2] = 0u;
        s->payload_pos[3] = 0u;
        return;
    }

    dsce_subc_frame_output_observe(s, in, &snap);

    for (b = 0; b < 2u; ++b) {
        for (c = 0; c < 4u; ++c) {
            const FrameOutSlotWrite* wslot = &bank_writes[b][c];
            unsigned need_half = c / 2u;
            unsigned col_core = c % 2u;
            bool selected;

            if (in->begin_band && ((in->begin_bank ? 1u : 0u) == b)) {
                s->banks[b][c].written = 0u;
                s->banks[b][c].chunk_count = 0u;
                s->banks[b][c].chunk_sum = 0u;
                s->banks[b][c].fault = false;
                fo_clear_seen_writer(wslot, s->max_height);
                continue;
            }

            selected = ((in->write_bank[col_core] ? 1u : 0u) == b) &&
                       ((in->write_half[col_core] ? 1u : 0u) == need_half);
            if (!selected) {
                continue;
            }

            if (in->write_valid[col_core] && snap.write_ready[col_core]) {
                if (s->banks[b][c].written < s->capacity) {
                    if (wslot->bytes != NULL) {
                        wslot->bytes[s->banks[b][c].written] = in->write_data[col_core];
                    }
                    s->banks[b][c].written += 1u;
                } else {
                    s->banks[b][c].fault = true;
                }
            }

            if (in->chunk_write[col_core] && !s->ready[b] && !s->banks[b][c].fault) {
                unsigned ci = (unsigned)in->chunk_index[col_core];
                unsigned cs = (unsigned)in->chunk_size[col_core];
                bool seen = fo_seen_get(&s->banks[b][c].seen, ci);
                if (ci >= s->max_height ||
                    ci >= (unsigned)in->slice_height ||
                    cs > s->max_chunk || seen) {
                    s->banks[b][c].fault = true;
                } else {
                    fo_seen_set(&wslot->seen, ci, true);
                    if (wslot->chunks != NULL) {
                        wslot->chunks[ci] = (uint16_t)cs;
                    }
                    s->banks[b][c].chunk_sum += cs;
                    s->banks[b][c].chunk_count += 1u;
                }
            }
        }
    }

    if (in->begin_band) {
        unsigned nb = in->begin_bank ? 1u : 0u;
        if (!s->ready[nb]) {
            s->index[nb] = in->begin_index;
            s->y[nb] = in->begin_y;
        } else {
            s->controller_fault = true;
        }
    }

    /* Seal uses the pre-edge (old) ready state so a band sealed on this edge is
       not consumable until a later cycle. */
    if (in->seal_band) {
        unsigned sb = in->seal_bank ? 1u : 0u;
        if (s->ready[sb]) {
            s->controller_fault = true;
        } else {
            bool ok = true;
            for (c = 0; c < 4u; ++c) {
                const FrameOutSlot* slot = &s->banks[sb][c];
                unsigned sum = 0u;
                unsigned cnt = 0u;
                unsigned r;
                for (r = 0; r < s->max_height && r < 32u; ++r) {
                    if (fo_seen_get(&slot->seen, r)) {
                        unsigned sz = slot->chunks != NULL ? (unsigned)slot->chunks[r] : 0u;
                        sum += sz;
                        cnt += 1u;
                    }
                }
                if (cnt != (unsigned)in->slice_height ||
                    sum != slot->written || slot->fault) {
                    ok = false;
                }
            }
            if (!ok) {
                s->controller_fault = true;
            } else {
                s->ready[sb] = true;
            }
        }
    }

    {
        unsigned rb = s->read_bank ? 1u : 0u;
        bool active = snap.band_ready[rb] &&
                      ((unsigned)s->index[rb] == s->next_index);
        unsigned col_idx = (s->column < 4u) ? s->column : 0u;
        unsigned cur_chunk = (unsigned)snap.chunk_bytes;
        bool meta_acc;
        bool pay_acc;
        unsigned take = 0u;
        bool meta_ok;
        bool advance;

        /* Defer data acceptance to the old snapshot's out_valid. */
        pay_acc = snap.out_valid && in->out_ready;
        if (pay_acc) {
            take = cur_chunk - s->chunk_pos;
            if (take > 4u) {
                take = 4u;
            }
        }

        /* Defer metadata acceptance to the old snapshot's chunk_valid. */
        meta_acc = snap.chunk_valid && in->chunk_ready;

        if (take != 0u) {
            s->chunk_pos += take;
            s->payload_pos[col_idx] += take;
        }
        if (meta_acc) {
            s->metadata_sent = true;
        }

        meta_ok = s->metadata_sent || meta_acc;
        advance = active && meta_ok && (s->chunk_pos >= cur_chunk);

        if (advance) {
            s->metadata_sent = false;
            s->chunk_pos = 0u;
            if (col_idx == 3u) {
                s->column = 0u;
                if (((unsigned)s->row + 1u) == (unsigned)in->slice_height) {
                    s->row = 0u;
                    s->payload_pos[0] = 0u;
                    s->payload_pos[1] = 0u;
                    s->payload_pos[2] = 0u;
                    s->payload_pos[3] = 0u;
                    s->ready[rb] = false;
                    s->read_bank = !s->read_bank;
                    s->next_index += 1u;
                } else {
                    s->row += 1u;
                }
            } else {
                s->column += 1u;
            }
        }
    }

    (void)fo_min_u;
    (void)FO_SLICE_BYTES;
}
