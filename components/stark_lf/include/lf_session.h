/*
 * lf_session.h — one 125 kHz read and one 1-Wire scan (TASKS.md STARK-1105, ADR-0034/0035). Pure:
 * the reader and the bus are callbacks, so both sessions are host-tested over the generated tag
 * captures and the modelled bus; stark_lf.c binds them to the transport.
 *
 * A read turns the carrier on, collects envelope edges into the caller's buffer, runs both
 * decoders on what it has every LF_SESSION_TRY_EDGES new edges, and stops as soon as one of them
 * has LF_SESSION_FRAMES agreeing frames, or at the timeout. The carrier is off again when it
 * returns, on every outcome. Nothing here prints an ID.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "em4100.h"
#include "hid_prox.h"
#include "lf_demod.h"
#include "onewire.h"
#include "stark_err.h"

#define LF_SESSION_TRY_EDGES 512u /* decode again after this many new edges */
/* A HID frame is about 1 200 edges (96 bits of 400 us at 32-40 us per edge), so the buffer
 * holds several: the newer half of it alone still holds three. */
#define LF_SESSION_BUF_EDGES 8192u
#define LF_SESSION_FRAMES    2u /* agreeing frames that make a read */
#define LF_SESSION_MAX_MS    5000u

typedef enum { LF_TAG_NONE = 0, LF_TAG_EM4100, LF_TAG_HID } lf_tag_kind_t;

typedef struct {
    lf_tag_kind_t kind;
    em4100_tag_t em; /* LF_TAG_EM4100 */
    hid_tag_t hid;   /* LF_TAG_HID */
    uint32_t edges;  /* edges collected */
    uint32_t elapsed_ms;
} lf_tag_t;

typedef struct {
    stark_err_t (*start)(void *ctx);
    size_t (*take)(void *ctx, lf_sym_t *out, size_t max, uint32_t timeout_ms);
    void (*stop)(void *ctx);
    uint32_t (*now_ms)(void *ctx);
    void *ctx;
} lf_reader_io_t;

/*
 * Read a tag for at most timeout_ms (clamped to LF_SESSION_MAX_MS) into buf[cap] (scratch).
 * STARK_OK: out->kind says which decoder read it. STARK_ERR_NOT_FOUND: no tag before the
 * timeout (out->edges says whether anything was heard). STARK_ERR_INVALID_ARG for a missing
 * argument or cap < 2 * LF_SESSION_TRY_EDGES; the reader's own error when it does not start.
 */
stark_err_t lf_session_read(const lf_reader_io_t *io, lf_sym_t *buf, size_t cap,
                            uint32_t timeout_ms, lf_tag_t *out);

/* One device found by a scan. */
typedef struct {
    uint8_t rom[OW_ROM_BYTES];
    bool has_temp;    /* a DS18B20 / DS1822 whose conversion and scratchpad read worked */
    bool temp_failed; /* a thermometer whose read failed */
    ds18b20_t temp;
} lf_ow_dev_t;

#define LF_OW_CONVERT_MS 750u /* the DS18B20's 12-bit conversion, worst case */

/*
 * Search the bus (at most max devices) and read every thermometer's temperature: Match ROM,
 * Convert T, wait LF_OW_CONVERT_MS through delay_ms, Match ROM, Read Scratchpad. STARK_OK with
 * *n devices (0 on an empty bus); STARK_ERR_IO when the bus answered nonsense (devices found
 * before it are kept in out and *n). Only stark_onewire's read commands reach the wire.
 */
stark_err_t lf_ow_scan(const ow_bus_t *bus, void (*delay_ms)(void *ctx, uint32_t ms), void *ctx,
                       lf_ow_dev_t *out, size_t max, size_t *n);

/* True for the families whose scratchpad is the DS18B20's (DS18B20, DS1822). */
bool lf_ow_is_thermometer(uint8_t family);
