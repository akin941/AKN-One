/*
 * lf_demod.h — Manchester demodulation of a 125 kHz tag's envelope (TASKS.md STARK-1101,
 * ADR-0034 §5). Pure: edge durations in, bits out through a callback; no I/O, no ESP-IDF.
 *
 * The input is what the LF module's comparator gives the RMT receiver: alternating levels as
 * signed durations in microseconds, + for high and - for low. One carrier cycle is 8 us
 * (125 kHz), so a tag at RF/64 sends a bit every 512 us and at RF/32 every 256 us. In
 * Manchester every bit has a level change in its middle, so the envelope's pulses are half a
 * bit (short) or a whole bit (long, when two halves of the same level meet across a boundary).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef int32_t lf_sym_t; /* + high, - low; microseconds */

#define LF_US_PER_CYCLE 8u /* 125 kHz carrier */
#define LF_BIT_BREAK    2u /* passed to the callback where the stream loses sync */

/* The bit period of an RF/<rate> tag, in microseconds (rate 32 -> 256, 64 -> 512). */
static inline uint32_t lf_bit_us(uint32_t rate)
{
    return rate * LF_US_PER_CYCLE;
}

/* How many half-bits a pulse spans at bit period bit_us: 1 for [bit/4, 3bit/4), 2 for
 * [3bit/4, 5bit/4], 0 for anything else (too short, too long, or zero). */
unsigned lf_halves(lf_sym_t s, uint32_t bit_us);

/* Called once per decoded bit (0 or 1) and with LF_BIT_BREAK where sync is lost: a pulse of no
 * valid length, two same-level pulses in a row, or a pair of half-bits with no change. */
typedef void (*lf_bit_fn)(void *ctx, uint8_t bit);

/*
 * Manchester-decode sym[0..n) at bit period bit_us. Each run of valid pulses is decoded on
 * whichever half-bit phase gives fewer invalid pairs (the first such phase on a tie). A
 * high-then-low pair is a 1 unless invert, a low-then-high pair a 0 unless invert. Returns the
 * number of bits passed to fn (breaks not counted); fn may be NULL to count only.
 */
size_t lf_manchester(const lf_sym_t *sym, size_t n, uint32_t bit_us, bool invert, lf_bit_fn fn,
                     void *ctx);
