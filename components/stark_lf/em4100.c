/*
 * em4100.c — EM4100 framing, parity and the frame search over demodulated bits
 * (TASKS.md STARK-1101). Pure; see em4100.h.
 */
#include "em4100.h"

#include <string.h>

#define HEADER_MASK (((uint64_t)1u << EM4100_HEADER_BITS) - 1u)

static unsigned parity4(unsigned v)
{
    v ^= v >> 2;
    v ^= v >> 1;
    return v & 1u;
}

em4100_fail_t em4100_frame(uint64_t frame, uint8_t *version, uint32_t *id)
{
    if (((frame >> (EM4100_FRAME_BITS - EM4100_HEADER_BITS)) & HEADER_MASK) != HEADER_MASK) {
        return EM4100_NO_HEADER;
    }
    if ((frame & 1u) != 0u) {
        return EM4100_STOP;
    }
    uint64_t data = 0u;
    unsigned cols = 0u;
    for (unsigned row = 0u; row < 10u; row++) {
        /* Row r: bits 54-5r .. 50-5r (4 data, then parity). */
        unsigned shift = 50u - 5u * row;
        unsigned five = (unsigned)((frame >> shift) & 0x1Fu);
        unsigned nibble = five >> 1;
        if (parity4(nibble) != (five & 1u)) {
            return EM4100_ROW_PARITY;
        }
        cols ^= nibble;
        data = (data << 4) | nibble;
    }
    unsigned colp = (unsigned)((frame >> 1) & 0xFu);
    if (cols != colp) {
        return EM4100_COL_PARITY;
    }
    if (version != NULL) {
        *version = (uint8_t)(data >> 32);
    }
    if (id != NULL) {
        *id = (uint32_t)(data & 0xFFFFFFFFu);
    }
    return EM4100_OK;
}

const char *em4100_fail_str(em4100_fail_t f)
{
    switch (f) {
        case EM4100_OK:
            return "ok";
        case EM4100_NO_HEADER:
            return "no header";
        case EM4100_STOP:
            return "stop bit";
        case EM4100_ROW_PARITY:
            return "row parity";
        case EM4100_COL_PARITY:
            return "column parity";
        default:
            return "?";
    }
}

/* The frame search: a 64-bit window over the bits since the last break. */
typedef struct {
    uint64_t win;
    unsigned have; /* bits in the window since the last break or frame, at most 64 */
    bool found;
    uint8_t version;
    uint32_t id;
    uint16_t frames;
    uint16_t others;
    em4100_fail_t fail; /* the furthest failure seen (a larger value got further) */
} scan_t;

static void on_bit(void *ctx, uint8_t bit)
{
    scan_t *s = ctx;
    if (bit == LF_BIT_BREAK) {
        s->have = 0u;
        return;
    }
    s->win = (s->win << 1) | (uint64_t)bit;
    if (s->have < EM4100_FRAME_BITS) {
        s->have++;
    }
    if (s->have < EM4100_FRAME_BITS) {
        return;
    }
    uint8_t version = 0u;
    uint32_t id = 0u;
    em4100_fail_t f = em4100_frame(s->win, &version, &id);
    if (f != EM4100_OK) {
        if (f > s->fail) {
            s->fail = f;
        }
        return;
    }
    if (!s->found) {
        s->found = true;
        s->version = version;
        s->id = id;
    }
    if (version == s->version && id == s->id) {
        if (s->frames < UINT16_MAX) {
            s->frames++;
        }
    } else if (s->others < UINT16_MAX) {
        s->others++;
    }
    s->have = 0u; /* the next frame needs 64 new bits */
}

stark_err_t em4100_decode(const lf_sym_t *sym, size_t n, em4100_tag_t *out)
{
    if (sym == NULL || out == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    static const uint8_t k_rates[2] = {64u, 32u};
    memset(out, 0, sizeof *out);
    out->fail = EM4100_NO_HEADER;
    bool any = false;
    for (unsigned r = 0u; r < 2u; r++) {
        for (unsigned inv = 0u; inv < 2u; inv++) {
            scan_t s;
            memset(&s, 0, sizeof s);
            s.fail = EM4100_NO_HEADER;
            (void)lf_manchester(sym, n, lf_bit_us(k_rates[r]), inv != 0u, on_bit, &s);
            if (s.found) {
                if (!any || s.frames > out->frames) {
                    out->version = s.version;
                    out->id = s.id;
                    out->rate = k_rates[r];
                    out->inverted = inv != 0u;
                    out->frames = s.frames;
                    out->others = s.others;
                    out->fail = EM4100_OK;
                }
                any = true;
            } else if (!any && s.fail > out->fail) {
                out->fail = s.fail;
            }
        }
    }
    return any ? STARK_OK : STARK_ERR_NOT_FOUND;
}
