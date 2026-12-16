/*
 * hid_prox.c — FSK2a demodulation, the HID frame search and the H10301 format
 * (TASKS.md STARK-1102). Pure; see hid_prox.h.
 */
#include "hid_prox.h"

#include <string.h>

/* A full period (two pulses) between 48 and 72 us is fc/8, from 72 to 100 us fc/10. */
#define PERIOD_MIN_US 48u
#define PERIOD_MID_US 72u
#define PERIOD_MAX_US 100u

static uint32_t mag(lf_sym_t s)
{
    return (s < 0) ? (uint32_t)(-(int64_t)s) : (uint32_t)s;
}

typedef struct {
    lf_bit_fn fn;
    void *ctx;
    size_t bits;
    int cls;         /* the run's class: 0, 1, or -1 for none */
    uint32_t run_us; /* its length */
} fsk_t;

static void flush(fsk_t *f)
{
    if (f->cls >= 0) {
        uint32_t n = (f->run_us + HID_BIT_US / 2u) / HID_BIT_US;
        for (uint32_t i = 0u; i < n; i++) {
            if (f->fn != NULL) {
                f->fn(f->ctx, (uint8_t)f->cls);
            }
            f->bits++;
        }
    }
    f->cls = -1;
    f->run_us = 0u;
}

static void lose_sync(fsk_t *f)
{
    flush(f);
    if (f->fn != NULL) {
        f->fn(f->ctx, LF_BIT_BREAK);
    }
}

size_t hid_fsk_demod(const lf_sym_t *sym, size_t n, lf_bit_fn fn, void *ctx)
{
    fsk_t f = {fn, ctx, 0u, -1, 0u};
    if (sym == NULL) {
        return 0u;
    }
    size_t i = 0u;
    while (i + 1u < n) {
        if ((sym[i] > 0) == (sym[i + 1u] > 0)) {
            lose_sync(&f);
            i++; /* re-pair from the next pulse */
            continue;
        }
        uint32_t p = mag(sym[i]) + mag(sym[i + 1u]);
        int cls = (p >= PERIOD_MIN_US && p < PERIOD_MID_US)    ? 0
                  : (p >= PERIOD_MID_US && p <= PERIOD_MAX_US) ? 1
                                                               : -1;
        if (cls < 0) {
            lose_sync(&f);
        } else {
            if (cls != f.cls) {
                flush(&f);
                f.cls = cls;
            }
            f.run_us += p;
        }
        i += 2u;
    }
    lose_sync(&f);
    return f.bits;
}

static unsigned parity(uint32_t v)
{
    unsigned p = 0u;
    while (v != 0u) {
        p ^= v & 1u;
        v >>= 1;
    }
    return p;
}

hid_fail_t hid_format(uint64_t data, hid_tag_t *out)
{
    out->data = data;
    out->bits = 0u;
    out->h10301 = false;
    out->facility = 0u;
    out->card = 0u;
    if (((data >> 37) & 1u) != 0u && (data >> 38) == 0u) {
        for (unsigned b = 37u; b-- > 0u;) {
            if (((data >> b) & 1u) != 0u) {
                out->bits = (uint8_t)b;
                break;
            }
        }
    }
    if (out->bits != 26u) {
        return HID_OK;
    }
    uint32_t w = (uint32_t)(data & 0x3FFFFFFu);
    unsigned even = parity((w >> 13) & 0xFFFu); /* bits 24..13 */
    unsigned odd = parity((w >> 1) & 0xFFFu);   /* bits 12..1 */
    if (((w >> 25) & 1u) != even || (w & 1u) == odd) {
        return HID_PARITY;
    }
    out->h10301 = true;
    out->facility = (uint8_t)((w >> 17) & 0xFFu);
    out->card = (uint16_t)((w >> 1) & 0xFFFFu);
    return HID_OK;
}

const char *hid_fail_str(hid_fail_t f)
{
    switch (f) {
        case HID_OK:
            return "ok";
        case HID_NOT_FSK:
            return "not fsk";
        case HID_NO_PREAMBLE:
            return "no preamble";
        case HID_MANCHESTER:
            return "manchester";
        case HID_PARITY:
            return "parity";
        default:
            return "?";
    }
}

/* The frame search: a 96-bit window (hi holds the top 32) over the raw bits. */
typedef struct {
    uint32_t hi;
    uint64_t lo;
    unsigned have;
    bool found;
    hid_tag_t tag;
    uint16_t frames;
    uint16_t others;
    hid_fail_t fail;
} scan_t;

static void on_bit(void *ctx, uint8_t bit)
{
    scan_t *s = ctx;
    if (bit == LF_BIT_BREAK) {
        s->have = 0u;
        return;
    }
    s->hi = (s->hi << 1) | (uint32_t)(s->lo >> 63);
    s->lo = (s->lo << 1) | (uint64_t)bit;
    if (s->have < HID_RAW_BITS) {
        s->have++;
    }
    if (s->have < HID_RAW_BITS || (s->hi >> 24) != HID_PREAMBLE) {
        return;
    }
    uint64_t data = 0u;
    for (unsigned k = 0u; k < HID_DATA_BITS; k++) {
        unsigned pos = 86u - 2u * k; /* the pair's second raw bit; the first is pos + 1 */
        unsigned a = (pos + 1u >= 64u) ? (unsigned)((s->hi >> (pos + 1u - 64u)) & 1u)
                                       : (unsigned)((s->lo >> (pos + 1u)) & 1u);
        unsigned b = (pos >= 64u) ? (unsigned)((s->hi >> (pos - 64u)) & 1u)
                                  : (unsigned)((s->lo >> pos) & 1u);
        if (a == b) {
            if (s->fail < HID_MANCHESTER) {
                s->fail = HID_MANCHESTER;
            }
            return;
        }
        data = (data << 1) | (uint64_t)a;
    }
    hid_tag_t t;
    memset(&t, 0, sizeof t);
    if (hid_format(data, &t) != HID_OK) {
        s->fail = HID_PARITY;
        return;
    }
    if (!s->found) {
        s->found = true;
        s->tag = t;
    }
    if (data == s->tag.data) {
        if (s->frames < UINT16_MAX) {
            s->frames++;
        }
    } else if (s->others < UINT16_MAX) {
        s->others++;
    }
    s->have = 0u;
}

stark_err_t hid_decode(const lf_sym_t *sym, size_t n, hid_tag_t *out)
{
    if (sym == NULL || out == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    scan_t s;
    memset(&s, 0, sizeof s);
    s.fail = HID_NO_PREAMBLE;
    size_t raw = hid_fsk_demod(sym, n, on_bit, &s);
    memset(out, 0, sizeof *out);
    if (!s.found) {
        out->fail = (raw == 0u) ? HID_NOT_FSK : s.fail;
        return STARK_ERR_NOT_FOUND;
    }
    *out = s.tag;
    out->frames = s.frames;
    out->others = s.others;
    out->fail = HID_OK;
    return STARK_OK;
}
