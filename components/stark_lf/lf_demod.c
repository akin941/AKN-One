/*
 * lf_demod.c — Manchester demodulation from envelope edge durations (TASKS.md STARK-1101).
 * Pure; see lf_demod.h.
 */
#include "lf_demod.h"

unsigned lf_halves(lf_sym_t s, uint32_t bit_us)
{
    uint32_t d = (s < 0) ? (uint32_t)(-(int64_t)s) : (uint32_t)s;
    uint32_t q = bit_us / 4u; /* a quarter bit */
    if (q == 0u || d < q) {
        return 0u;
    }
    if (d < 3u * q) {
        return 1u;
    }
    if (d <= 5u * q) {
        return 2u;
    }
    return 0u;
}

/* One walk over a run of valid pulses [a, b) on half-bit phase `phase` (0: the first half
 * starts a bit; 1: it ends one, and is skipped). Counts the invalid pairs and, when fn is not
 * NULL, emits the bits (an invalid pair as a break). */
typedef struct {
    lf_bit_fn fn;
    void *ctx;
    bool invert;
    size_t bits;
} emit_t;

static size_t walk(const lf_sym_t *sym, size_t a, size_t b, uint32_t bit_us, unsigned phase,
                   emit_t *e)
{
    size_t invalid = 0u;
    size_t h = 0u; /* index of the next half-bit in the run */
    bool first_high = false;
    for (size_t i = a; i < b; i++) {
        bool high = sym[i] > 0;
        unsigned k = lf_halves(sym[i], bit_us);
        for (unsigned j = 0u; j < k; j++, h++) {
            if (h < phase) {
                continue; /* the tail of a bit that started before the run */
            }
            if (((h - phase) & 1u) == 0u) {
                first_high = high;
                continue;
            }
            if (first_high == high) {
                invalid++;
                if (e != NULL && e->fn != NULL) {
                    e->fn(e->ctx, LF_BIT_BREAK);
                }
                continue;
            }
            if (e != NULL) {
                uint8_t bit = (first_high != e->invert) ? 1u : 0u;
                if (e->fn != NULL) {
                    e->fn(e->ctx, bit);
                }
                e->bits++;
            }
        }
    }
    return invalid;
}

size_t lf_manchester(const lf_sym_t *sym, size_t n, uint32_t bit_us, bool invert, lf_bit_fn fn,
                     void *ctx)
{
    emit_t e = {fn, ctx, invert, 0u};
    if (sym == NULL) {
        return 0u;
    }
    size_t a = 0u;
    while (a < n) {
        /* A run: valid pulses whose levels alternate. */
        if (lf_halves(sym[a], bit_us) == 0u) {
            a++;
            continue;
        }
        size_t b = a + 1u;
        while (b < n && lf_halves(sym[b], bit_us) != 0u && (sym[b] > 0) != (sym[b - 1u] > 0)) {
            b++;
        }
        size_t bad0 = walk(sym, a, b, bit_us, 0u, NULL);
        size_t bad1 = walk(sym, a, b, bit_us, 1u, NULL);
        (void)walk(sym, a, b, bit_us, (bad1 < bad0) ? 1u : 0u, &e);
        if (fn != NULL) {
            fn(ctx, LF_BIT_BREAK);
        }
        a = b;
    }
    return e.bits;
}
