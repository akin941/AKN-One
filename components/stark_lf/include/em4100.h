/*
 * em4100.h — EM4100 / EM4102 125 kHz read-only tag decode (TASKS.md STARK-1101, ADR-0034 §5).
 * Pure; clean-room from the EM Microelectronic EM4100 datasheet's memory map.
 *
 * A frame is 64 bits, sent repeatedly, most significant first:
 *   9 header bits of 1
 *   10 rows of 4 data bits and an even row parity bit (the first 2 rows: the 8-bit version /
 *   customer code; the other 8: the 32-bit ID, most significant nibble first)
 *   4 even column parity bits (one per data column)
 *   a stop bit of 0
 * The header cannot occur inside a frame: no run of ones in rows, parities and stop is longer
 * than 8. The decoded ID is a struct for the screen and the card; nothing here prints it.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "lf_demod.h"
#include "stark_err.h"

#define EM4100_FRAME_BITS  64u
#define EM4100_HEADER_BITS 9u

typedef enum {
    EM4100_OK = 0,
    EM4100_NO_HEADER,  /* no 9-bit header in the stream */
    EM4100_STOP,       /* a header and 64 bits, but the stop bit is 1 */
    EM4100_ROW_PARITY, /* a row's even parity fails */
    EM4100_COL_PARITY, /* a column's even parity fails */
} em4100_fail_t;

typedef struct {
    uint8_t version;    /* the first 8 data bits (version / customer code) */
    uint32_t id;        /* the 32-bit unique ID */
    uint8_t rate;       /* 64 or 32: RF/<rate> */
    bool inverted;      /* the envelope's polarity was the other one */
    uint16_t frames;    /* complete frames that decoded to this version and ID */
    uint16_t others;    /* complete frames that decoded to something else */
    em4100_fail_t fail; /* why nothing decoded (EM4100_OK when something did) */
} em4100_tag_t;

/* Check one 64-bit frame (bit 63 first on the air). EM4100_OK fills *version and *id. */
em4100_fail_t em4100_frame(uint64_t frame, uint8_t *version, uint32_t *id);

/* Text for a fail reason ("no header", "stop bit", "row parity", "column parity", "ok"). */
const char *em4100_fail_str(em4100_fail_t f);

/*
 * Decode an envelope capture. Tries RF/64 then RF/32, each at both polarities, and keeps the
 * reading with the most agreeing frames (the first on a tie). STARK_OK: out holds the tag and
 * its frame counts. STARK_ERR_NOT_FOUND: no complete valid frame; out->fail says how far the
 * best attempt got. STARK_ERR_INVALID_ARG: sym or out is NULL.
 */
stark_err_t em4100_decode(const lf_sym_t *sym, size_t n, em4100_tag_t *out);
