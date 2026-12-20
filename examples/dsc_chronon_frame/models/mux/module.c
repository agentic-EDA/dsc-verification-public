#include "storage_abi.h"
#include <stdbool.h>
#include <stdint.h>

#define MUX_FIFO_WORDS 256u
#define MUX_SIZE_DEPTH 256u
#define MUX_FIFO_BITS (MUX_FIFO_WORDS * 64u)  /* 16384 */
#define MUX_NUM_STREAMS 4u

static unsigned mux_num_ssps(const cfg_t* c) {
    return (c != 0 && c->native_422 != 0) ? 4u : 3u;
}

static unsigned mux_delay_groups(const cfg_t* c) {
    if (c == 0) return 0u;
    return (unsigned)(c->mux_word_size + 4 * c->bits_per_component + 1);
}

void dsce_subc_mux_observe(const MuxCState* st, const MuxCIn* in, const MuxQueues* q, MuxCPorts* p) {
    unsigned c;
    const cfg_t* cfg = in->config;
    const unsigned ns = mux_num_ssps(cfg);
    bool ready;
    bool eligible;
    unsigned dg;

    p->push_ready = false;
    p->drained = false;
    p->quiescent = false;
    p->out_valid = false;
    p->fault = false;
    p->word = 0;
    p->bytes = 0;
    p->byte_count = 0;
    p->completed = 0;

    {
        const bool pf = st->fault;
        const bool flush = in->flush;
        ready = !flush && !pf;
        for (c = 0; c < ns; ++c) {
            unsigned bits = 0, sizes = 0;
            uint32_t len;
            if (q != 0 && q->bit_count != 0) bits = q->bit_count(q->state, c);
            if (q != 0 && q->length_count != 0) sizes = q->length_count(q->state, c);
            len = in->push_length[c];
            if (sizes >= MUX_SIZE_DEPTH) ready = false;
            if ((uint64_t)bits + (uint64_t)len > (uint64_t)MUX_FIFO_BITS) ready = false;
            if ((uint64_t)len > 64ull) ready = false;
        }
    }
    p->push_ready = ready;

    dg = mux_delay_groups(cfg);
    if (in->flush) {
        eligible = st->completed < st->accepted;
    } else {
        eligible = (st->accepted > dg + 1u) && (st->completed < st->accepted - (dg + 1u));
    }

    p->out_valid = (st->phase == MUX_SEND);
    p->word = st->held_word;
    p->bytes = (uint8_t)(cfg ? (cfg->mux_word_size / 8) : 0);
    p->drained = in->flush && (st->phase == MUX_WAIT) && (st->completed == st->accepted);
    p->quiescent = (st->phase == MUX_WAIT) && !eligible;
    p->completed = st->completed;
    p->byte_count = st->byte_count;
    p->fault = st->fault;
}

void dsce_subc_mux_tick(MuxCState* st, const MuxCIn* in, const MuxQueues* q, const MuxQueueWrites* w) {
    unsigned c;
    const cfg_t* cfg = in->config;
    const unsigned ns = mux_num_ssps(cfg);

    if (!in->rst_n || in->clear) {
        for (c = 0; c < MUX_NUM_STREAMS; ++c) {
            if (w != 0 && w->clear != 0) w->clear(w->state, c);
            st->funnel[c] = 0;
        }
        st->held_word = 0;
        st->held_bits = 0;
        st->active = 0;
        st->accepted = 0;
        st->completed = 0;
        st->byte_count = 0;
        st->phase = MUX_WAIT;
        st->fault = false;
        return;
    }

    {
        bool pf = st->fault;
        bool ready;
        bool push;
        bool eligible;
        unsigned dg;
        unsigned mux_word_size;
        unsigned bytes_per_word;
        unsigned avail[MUX_NUM_STREAMS];
        uint64_t nw[MUX_NUM_STREAMS];
        unsigned active;
        bool need_word;
        unsigned cur_funnel;
        bool out_valid;
        bool consume_word;
        bool consume_check;
        bool consume;
        unsigned next_active;
        int next_phase;
        uint64_t next_held_word;
        unsigned next_held_bits;
        unsigned next_completed;
        unsigned next_byte_count;

        /* ---- push_ready (from old state) ---- */
        {
            const bool flush = in->flush;
            ready = !flush && !pf;
            for (c = 0; c < ns; ++c) {
                unsigned bits = 0, sizes = 0;
                uint32_t len;
                if (q != 0 && q->bit_count != 0) bits = q->bit_count(q->state, c);
                if (q != 0 && q->length_count != 0) sizes = q->length_count(q->state, c);
                len = in->push_length[c];
                if (sizes >= MUX_SIZE_DEPTH) ready = false;
                if ((uint64_t)bits + (uint64_t)len > (uint64_t)MUX_FIFO_BITS) ready = false;
                if ((uint64_t)len > 64ull) ready = false;
            }
        }

        push = in->push_valid && ready;

        /* ---- eligibility (old state) ---- */
        dg = mux_delay_groups(cfg);
        if (in->flush) {
            eligible = st->completed < st->accepted;
        } else {
            eligible = (st->accepted > dg + 1u) && (st->completed < st->accepted - (dg + 1u));
        }

        mux_word_size = cfg ? (unsigned)cfg->mux_word_size : 0u;
        bytes_per_word = mux_word_size / 8u;

        /* ---- next_word / available_bits per stream (from old state) ---- */
        for (c = 0; c < MUX_NUM_STREAMS; ++c) {
            unsigned bc = 0;
            unsigned ab;
            unsigned i;
            uint64_t v64 = 0;
            if (q != 0 && q->bit_count != 0) bc = q->bit_count(q->state, c);
            ab = bc < mux_word_size ? bc : mux_word_size;
            avail[c] = ab;
            for (i = 0; i < ab; ++i) {
                bool b = false;
                if (q != 0 && q->bit_at != 0 && i < bc) b = q->bit_at(q->state, c, i);
                if (b) v64 |= (1ull << (63u - i));
            }
            nw[c] = v64;
        }

        /* ---- old-state controls ---- */
        active = st->active;
        need_word = false;
        cur_funnel = 0;
        if (active < MUX_NUM_STREAMS) {
            cur_funnel = st->funnel[active];
            need_word = cur_funnel < in->max_size[active];
        }

        out_valid = (st->phase == MUX_SEND);
        consume_word = out_valid && in->out_ready;
        consume_check = (st->phase == MUX_CHECK) && !need_word &&
                        (active < MUX_NUM_STREAMS) &&
                        (q != 0 && q->length_count != 0 && q->length_count(q->state, active) != 0);
        consume = consume_word || consume_check;

        /* ---- FSM next state ---- */
        next_active = active;
        next_phase = st->phase;
        next_held_word = st->held_word;
        next_held_bits = st->held_bits;
        next_completed = st->completed;
        next_byte_count = st->byte_count;

        if (st->phase == MUX_WAIT) {
            if (eligible) {
                next_active = 0;
                next_phase = MUX_CHECK;
            }
        } else if (st->phase == MUX_CHECK) {
            if (active < MUX_NUM_STREAMS) {
                unsigned nlen = (q != 0 && q->length_count != 0) ? q->length_count(q->state, active) : 0u;
                if (nlen == 0) {
                    pf = true;
                } else if (need_word) {
                    next_held_word = nw[active];
                    next_held_bits = avail[active];
                    next_phase = MUX_SEND;
                }
            } else {
                pf = true;
            }
        }

        /* ---- consume effects (old-state quantities) ---- */
        if (consume && active < MUX_NUM_STREAMS) {
            unsigned wb;
            unsigned nsz = 0;
            bool have_size;
            long nf;

            if (consume_word) {
                unsigned pop;
                next_byte_count = st->byte_count + bytes_per_word;
                pop = st->held_bits;
                while (pop > 0 && q != 0 && q->bit_count != 0 && q->bit_count(q->state, active) > 0) {
                    if (w != 0 && w->pop_bit != 0) w->pop_bit(w->state, active);
                    --pop;
                }
            }

            wb = consume_word ? mux_word_size : 0u;
            have_size = (q != 0 && q->length_count != 0 && q->length_count(q->state, active) > 0);
            if (have_size) {
                nsz = (q->first_length != 0) ? (unsigned)q->first_length(q->state, active) : 0u;
                if (st->funnel[active] + wb < nsz) {
                    pf = true;
                }
                if (w != 0 && w->pop_length != 0) w->pop_length(w->state, active);
            } else {
                pf = true;
            }
            nf = (long)st->funnel[active] + (long)wb - (long)nsz;
            if (nf < 0) {
                pf = true;
                st->funnel[active] = 0;
            } else {
                st->funnel[active] = (unsigned)nf;
            }

            if (active + 1u == ns) {
                if (st->completed < 0xFFFFFFFFu) next_completed = st->completed + 1u;
                next_phase = MUX_WAIT;
                next_active = 0;
            } else {
                next_active = active + 1u;
                next_phase = MUX_CHECK;
            }
        }

        /* ---- push into streams (old state) ---- */
        if (push) {
            for (c = 0; c < ns; ++c) {
                uint64_t len = (uint64_t)in->push_length[c];
                unsigned n;
                uint64_t v;
                unsigned i;
                if (len > 64ull) {
                    pf = true;
                    continue;
                }
                n = (unsigned)len;
                v = in->push_bits[c];
                for (i = 0; i < n; ++i) {
                    unsigned shift = n - 1u - i;
                    bool b = ((v >> shift) & 1ull) != 0ull;
                    if (w != 0 && w->push_bit != 0) w->push_bit(w->state, c, b);
                }
                if (w != 0 && w->push_length != 0) w->push_length(w->state, c, (uint8_t)n);
            }
            if (st->accepted < 0xFFFFFFFFu) st->accepted += 1u;
        }

        /* ---- commit ---- */
        st->active = next_active;
        st->phase = next_phase;
        st->held_word = next_held_word;
        st->held_bits = next_held_bits;
        st->completed = next_completed;
        st->byte_count = next_byte_count;
        st->fault = pf;
    }
}
