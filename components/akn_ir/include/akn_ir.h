/*
 * akn_ir.h — L3 infrared service (TASKS.md AKN-0303/0304, ADR-0019).
 *
 * Receive-first: the RMT RX channel on IR_RX is created at boot but only
 * listens while an app has turned it on. Each received frame is converted
 * to timings, decoded (ir_codec.h), kept in a small ring and announced as
 * AKN_EVT_SYSTEM / AKN_SYS_IR with system.arg = AKN_IR_EVT_RX.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "ir_types.h"
#include "akn_err.h"

/* AKN_EVT_SYSTEM system.id (ARCHITECTURE §6.3 keeps the id table). */
#define AKN_SYS_IR 4u

enum {
    AKN_IR_EVT_RX = 1,        /* a capture is ready: akn_ir_take() */
    AKN_IR_EVT_TX_DONE = 2,   /* AKN-0304 */
    AKN_IR_EVT_TX_FAILED = 3, /* AKN-0304 */
    AKN_IR_EVT_TX_STOPPED = 4, /* akn_ir_transmit_stop() ended it (AKN-0015) */
};

typedef struct {
    uint32_t frames;    /* captures received */
    uint32_t decoded;   /* ... that matched a protocol */
    uint32_t unknown;   /* ... that did not (kept as raw timings) */
    uint32_t overflows; /* frames longer than IR_MAX_DURATIONS (dropped) */
    uint32_t dropped;   /* captures pushed out of the full ring */
    uint32_t tx;        /* transmissions completed (AKN-0304) */
} akn_ir_stats_t;

/* Creates the RMT channel(s) and the IR task; RX stays off. Each channel is
 * optional (AKN-0015): a missing pin or a channel that fails to come up
 * leaves that direction unavailable and logs `ir: receiver not fitted` /
 * `ir: transmitter not fitted`; when neither is available it logs
 * `ir: not fitted` and returns AKN_OK. AKN_ERR_STATE if already initialised;
 * AKN_ERR_IO when a wanted channel failed. Logs `ir: init rx=<gpio> tx=<gpio>`. */
akn_err_t akn_ir_init(void);

/* The board has the pins and both channels came up (AKN-0504). */
bool akn_ir_fitted(void);
/* Per-direction availability (AKN-0015): the app opens even when optional IR
 * hardware is absent and reports the missing half on screen. */
bool akn_ir_rx_available(void);
bool akn_ir_tx_available(void);

/* Listening on / off (`ir: rx on` / `ir: rx off`). Any task. */
akn_err_t akn_ir_rx_start(void);
akn_err_t akn_ir_rx_stop(void);

/*
 * Starts a transmission of s (and `repeats` more frames at the protocol's
 * period) and returns at once; AKN_SYS_IR TX_DONE or TX_FAILED follows.
 * Call only after the user confirmed (SECURITY_SCOPE §4.2). The gate
 * (ir_tx_guard.h) refuses with AKN_ERR_INVALID_ARG anything outside its
 * limits — at most 1 s of signal, 3 repeats, a 30–60 kHz carrier — and
 * with AKN_ERR_BUSY a transmission still running or one started less than
 * CONFIG_AKN_IR_TX_MIN_INTERVAL_MS after the previous one ended. Each one
 * is logged (`ir: tx <proto> addr= cmd= carrier= dur= repeats=`, then
 * `ir: tx done` / `ir: tx failed: <err>`). AKN_ERR_NOT_SUPPORTED without
 * IR. (AKN-0304)
 */
akn_err_t akn_ir_transmit(const ir_signal_t *s, uint8_t repeats);

/* Stops a running transmission as soon as the IR task can abort the RMT
 * channel; AKN_IR_EVT_TX_STOPPED follows (`ir: tx stopped`). Idempotent:
 * AKN_OK when nothing is being sent, AKN_ERR_NOT_SUPPORTED without TX. */
akn_err_t akn_ir_transmit_stop(void);

/* The oldest capture; AKN_ERR_NOT_FOUND when there is none. Any task. */
akn_err_t akn_ir_take(ir_signal_t *out);

akn_err_t akn_ir_stats(akn_ir_stats_t *out);
