#include "storage_abi.h"

static uint32_t ob_occupancy(const OutCState *s) {
    return (s->write >= s->read) ? (s->write - s->read) : 0u;
}

static uint8_t ob_extract_byte(uint64_t data, uint32_t i) {
    uint32_t shift = 8u * (7u - i);
    return (uint8_t)((data >> shift) & 0xFFu);
}

void dsce_subc_output_observe(const OutCState *s, const OutCIn *in,
                              const uint8_t *bytes, const uint16_t *sizes,
                              FlagReader fr, OutCPorts *out) {
    const uint32_t cap = s->capacity;
    const uint32_t height = s->height;
    const uint32_t occupancy = ob_occupancy(s);
    const uint32_t nbytes = (uint32_t)in->in_bytes;

    (void)bytes;

    out->in_ready = false;
    out->out_valid = false;
    out->chunk_valid = false;
    out->drained = false;
    out->fault = false;
    out->written_bytes = 0;
    out->high_watermark = 0;
    out->chunk_data = 0;
    out->out_data = 0;

    {
        const int in_range = (nbytes >= 1u) && (nbytes <= 8u);
        const int room = (occupancy + nbytes) <= cap;
        out->in_ready = (!s->sealed) && in_range && room;
    }

    {
        const int ahead = (s->read < s->write);
        out->out_valid = ahead || (s->sealed && (s->read < s->length));
        if (ahead) {
            uint32_t idx = (cap != 0u) ? (s->read % cap) : 0u;
            out->out_data = bytes[idx];
        } else {
            out->out_data = 0u;
        }
    }

    out->written_bytes = s->write;
    out->high_watermark = s->peak;

    {
        const int chunk_pending =
            s->sealed && (s->chunk_read < (uint32_t)s->chunks);
        out->chunk_valid = chunk_pending;

        if (in->vbr) {
            if (chunk_pending) {
                uint32_t idx = s->chunk_read;
                int valid = (idx < height) &&
                            fr.get(fr.context, (unsigned)idx);
                if (valid) {
                    out->chunk_data = sizes[idx];
                } else {
                    out->chunk_data = 0;
                }
            } else {
                out->chunk_data = 0;
            }
        } else {
            out->chunk_data = in->cbr_chunk_size;
        }
    }

    out->drained = s->sealed && (s->read == s->length) &&
                   (s->chunk_read == (uint32_t)s->chunks);
    out->fault = s->fault;
}

void dsce_subc_output_tick(OutCState *s, const OutCIn *in,
                           uint8_t *bytes, uint16_t *sizes,
                           FlagReader fr, FlagWriter fw) {
    const uint32_t cap = s->capacity;
    const uint32_t height = s->height;

    (void)fr;

    if ((!in->rst_n) || in->clear) {
        s->write = 0;
        s->read = 0;
        s->length = 0;
        s->chunk_read = 0;
        s->peak = 0;
        s->chunks = 0;
        s->sealed = false;
        s->fault = false;
        {
            uint32_t i;
            for (i = 0; i < height; ++i) {
                sizes[i] = 0;
                fw.set(fw.context, (unsigned)i, false);
            }
        }
        return;
    }

    {
        const int pre_chunk_valid =
            s->sealed && (s->chunk_read < (uint32_t)s->chunks);

        const uint32_t occupancy = ob_occupancy(s);
        const uint32_t nbytes = (uint32_t)in->in_bytes;

        const int in_range = (nbytes >= 1u) && (nbytes <= 8u);
        const int room = (occupancy + nbytes) <= cap;
        const int in_ready = (!s->sealed) && in_range && room;
        const int push = in->in_valid && in_ready;

        const int ahead = (s->read < s->write);
        const int out_valid = ahead || (s->sealed && (s->read < s->length));
        const int pop = out_valid && in->out_ready;

        uint32_t next_occupancy = occupancy;
        if (push) next_occupancy += nbytes;
        if (pop && ahead) next_occupancy -= 1u;

        if (next_occupancy > s->peak) s->peak = next_occupancy;

        if (push) {
            uint32_t i;
            for (i = 0; i < nbytes; ++i) {
                uint8_t byte = ob_extract_byte(in->in_data, i);
                uint32_t idx = (cap != 0u) ? ((s->write + i) % cap) : 0u;
                bytes[idx] = byte;
            }
            s->write += nbytes;
        }

        if (pop) {
            s->read += 1u;
        }

        if (in->in_valid && ((nbytes == 0u) || (nbytes > 8u))) {
            s->fault = true;
        }

        if (in->write_chunk) {
            uint32_t idx = (uint32_t)in->chunk_index;
            if (idx < height) {
                sizes[idx] = in->chunk_size;
                fw.set(fw.context, (unsigned)idx, true);
            } else {
                s->fault = true;
            }
        }

        if (in->seal) {
            uint32_t seal_chunks_u = (uint32_t)in->seal_chunks;
            int bad = (in->seal_bytes < s->write) ||
                      (seal_chunks_u > height) || push || s->sealed;

            if (bad) {
                s->fault = true;
            } else {
                s->length = in->seal_bytes;
                s->chunks = in->seal_chunks;
                s->sealed = true;

                if (in->vbr) {
                    uint16_t this_index = in->chunk_index;
                    int writing_now = in->write_chunk;
                    uint32_t i;
                    for (i = 0; i < height; ++i) {
                        if (i < seal_chunks_u) {
                            int already = fr.get(fr.context, (unsigned)i);
                            int being_written =
                                writing_now &&
                                (this_index == (uint16_t)i);
                            if ((!already) && (!being_written)) {
                                s->fault = true;
                            }
                        }
                    }
                }
            }
        }

        if (pre_chunk_valid && in->chunk_ready) {
            s->chunk_read += 1u;
        }
    }
}
