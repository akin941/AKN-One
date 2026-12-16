/*
 * hid_prox.h — HID Prox 125 kHz FSK read (TASKS.md STARK-1102, ADR-0034 §5). Pure.
 *
 * FSK2a at RF/50: every bit lasts 50 carrier cycles (400 us); during a 0 the tag's envelope
 * toggles at fc/8 (a 64 us period), during a 1 at fc/10 (80 us). The comparator gives the RMT
 * receiver those toggles as alternating signed durations (lf_sym_t). A frame is 96 raw bits:
 * the preamble 0x1D (00011101) and 44 data bits Manchester-coded as pairs (1 = "10", 0 = "01").
 *
 * Of the 44 data bits, a format of n <= 36 bits sits in bits n-1..0 under a sentinel 1 at bit n,
 * with bit 37 set and bits 43..38 clear (the convention shared by the readers this family is
 * checked against at bring-up). H10301 is the 26-bit format: an even parity over the next 12
 * bits, an 8-bit facility code, a 16-bit card number, and an odd parity over the 12 before it
 * (HID's published card-format description). Nothing here prints a code or a card number.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lf_demod.h"
#include "stark_err.h"

#define HID_BIT_US     400u /* RF/50 */
#define HID_PERIOD0_US 64u  /* fc/8: a 0 */
#define HID_PERIOD1_US 80u  /* fc/10: a 1 */
#define HID_RAW_BITS   96u
#define HID_DATA_BITS  44u
#define HID_PREAMBLE   0x1Du

typedef enum {
    HID_OK = 0,
    HID_NOT_FSK,     /* no run of fc/8 or fc/10 periods at all */
    HID_NO_PREAMBLE, /* FSK, but no preamble and 88 Manchester bits after it */
    HID_MANCHESTER,  /* a preamble, then a pair that is not 10 or 01 */
    HID_PARITY,      /* a 26-bit H10301 frame whose parity fails */
} hid_fail_t;

typedef struct {
    uint64_t data;    /* the 44 data bits, bit 43 first on the air */
    uint8_t bits;     /* the format length from the sentinel, or 0 when there is none */
    bool h10301;      /* a 26-bit frame with both parities right */
    uint8_t facility; /* H10301 only */
    uint16_t card;    /* H10301 only */
    uint16_t frames;  /* complete frames that decoded to this data */
    uint16_t others;  /* complete frames that decoded to other data */
    hid_fail_t fail;  /* why nothing decoded (HID_OK when something did) */
} hid_tag_t;

/* Demodulate FSK2a into raw bits through fn (LF_BIT_BREAK where sync is lost). Returns the
 * number of raw bits passed (breaks not counted). */
size_t hid_fsk_demod(const lf_sym_t *sym, size_t n, lf_bit_fn fn, void *ctx);

/* The format length and the H10301 fields of 44 data bits. Returns HID_OK or HID_PARITY. */
hid_fail_t hid_format(uint64_t data, hid_tag_t *out);

const char *hid_fail_str(hid_fail_t f);

/* Decode a capture. STARK_OK: out holds the frame. STARK_ERR_NOT_FOUND: nothing decoded,
 * out->fail says how far it got. STARK_ERR_INVALID_ARG: sym or out is NULL. */
stark_err_t hid_decode(const lf_sym_t *sym, size_t n, hid_tag_t *out);
