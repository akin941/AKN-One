/*
 * deauth_ctrl.h — pure deauth/disassociation controller (TASKS.md AKN-0006,
 * ADR-0057): a deterministic state machine that builds deauth or disassoc
 * frames through dot11_mgmt_build() and hands them to a caller-supplied TX
 * callback on each due tick.
 *
 * No ESP-IDF header, no clock and no radio call: timestamps come from the
 * caller (the app reads akn_hal_now_us(); host tests feed a fake clock) and
 * transmission is a callback, so every transition, counter and byte vector
 * is host-testable. The target is an AP BSSID with either a client MAC or a
 * broadcast destination, on a channel from 1..14, with a reason code, a
 * bounded interval and a bounded duration.
 *
 * State machine:
 *   IDLE --confirm()--> CONFIRMED --start()--> RUNNING
 *   RUNNING --tick() at deadline--> STOPPED(done)
 *   RUNNING --tick() past deadline + grace--> STOPPED(timeout)
 *   RUNNING --stop()/stop_user()--> STOPPED(user)
 *   RUNNING --build or TX failure--> STOPPED(error)
 *   CONFIRMED --stop()--> IDLE (cancelled before any transmission)
 * A STOPPED controller may be re-confirmed for another run; reset() returns
 * it to IDLE with all counters cleared.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/* Fixed policy bounds: the app only offers values inside them and the
 * controller refuses anything outside. */
#define DEAUTH_MIN_INTERVAL_MS 50u
#define DEAUTH_MAX_INTERVAL_MS 5000u
#define DEAUTH_MIN_DURATION_MS 100u
#define DEAUTH_MAX_DURATION_MS 60000u

/* A tick that arrives this long after the duration elapsed is reported as a
 * timeout rather than a normal completion (the caller stalled). */
#define DEAUTH_TIMEOUT_GRACE_MS 1000u

/* The two frame kinds this controller emits. Kept separate from the
 * builder's dot11_mgmt_kind_t so including both the receive-side survey
 * headers (dot11_frame.h macros) and this controller never collides. */
typedef enum {
    DEAUTH_KIND_DEAUTH = 0,
    DEAUTH_KIND_DISASSOC,
} deauth_kind_t;

/* A MAC address, six octets (same layout as dot11_mac_t). */
#define DEAUTH_MAC_LEN 6u
typedef struct {
    uint8_t a[DEAUTH_MAC_LEN];
} deauth_mac_t;

typedef enum {
    DEAUTH_STATE_IDLE = 0,
    DEAUTH_STATE_CONFIRMED,
    DEAUTH_STATE_RUNNING,
    DEAUTH_STATE_STOPPED,
} deauth_state_t;

typedef enum {
    DEAUTH_STOP_NONE = 0,
    DEAUTH_STOP_DONE,    /* bounded duration elapsed normally */
    DEAUTH_STOP_USER,    /* stop() / stop_user() while running */
    DEAUTH_STOP_ERROR,   /* frame build or TX callback failed */
    DEAUTH_STOP_TIMEOUT, /* deadline passed by more than DEAUTH_TIMEOUT_GRACE_MS */
} deauth_stop_reason_t;

/* What to send. kind is DEAUTH_KIND_DEAUTH or DEAUTH_KIND_DISASSOC. broadcast
 * sends Address 1 = FF:FF:FF:FF:FF:FF (client is ignored); otherwise Address
 * 1 is client, which must be a unicast MAC different from the BSSID. bssid is
 * Address 2 (TA) and Address 3; a broadcast target (no AP) may use the
 * broadcast address here. reason_code is the 802.11 reason code (1..255). */
typedef struct {
    deauth_kind_t kind;
    deauth_mac_t bssid;
    deauth_mac_t client;
    bool broadcast;
    uint8_t channel;     /* 1..14 */
    uint8_t reason_code; /* 1..255 */
    uint16_t interval_ms;
    uint32_t duration_ms;
} deauth_cfg_t;

/* Supplied by the caller on each due tick; returns AKN_OK when the frame was
 * transmitted. A non-OK result stops the run with DEAUTH_STOP_ERROR. */
typedef akn_err_t (*deauth_tx_fn)(void *ctx, const uint8_t *frame, size_t len);

typedef struct {
    deauth_state_t state;
    deauth_stop_reason_t stop_reason;
    deauth_cfg_t cfg;
    uint64_t started_us;    /* start() timestamp */
    uint64_t next_due_us;   /* next frame due (start + k*interval, rate-limited) */
    uint64_t last_tick_us;  /* latest tick/stop timestamp */
    uint32_t frames_sent;   /* frames accepted by the TX callback */
    uint32_t tx_calls;      /* callback invocations */
    uint32_t tx_errors;     /* callback failures */
    uint32_t elapsed_ms;    /* run time shown, clamped to duration */
    uint32_t remaining_ms;  /* duration - elapsed_ms */
} deauth_ctrl_t;

/* Zero the controller into IDLE. */
void deauth_ctrl_init(deauth_ctrl_t *c);

/* Validate cfg and arm a run: IDLE or STOPPED -> CONFIRMED, counters zeroed.
 * AKN_ERR_INVALID_ARG for a NULL pointer or an invalid configuration (bad
 * kind/channel/reason/bounds, zero or multicast BSSID/client, client equal
 * to the BSSID); AKN_ERR_STATE while already CONFIRMED or RUNNING. */
akn_err_t deauth_ctrl_confirm(deauth_ctrl_t *c, const deauth_cfg_t *cfg);

/* CONFIRMED -> RUNNING at now_us. The first frame is due on the first tick
 * at or after now_us. AKN_ERR_STATE unless CONFIRMED. */
akn_err_t deauth_ctrl_start(deauth_ctrl_t *c, uint64_t now_us);

/*
 * Advance the controller to now_us and, when a frame is due, build it into
 * a local 26-octet buffer and pass it to tx(ctx, frame, len). At most one
 * frame is sent per tick; after a send the next due time is now + interval.
 * Returns AKN_OK while running or when the deadline ends the run; the TX
 * callback's error when it fails (and the state becomes STOPPED with reason
 * ERROR); AKN_ERR_STATE when not RUNNING; AKN_ERR_INVALID_ARG for NULL
 * pointers or a timestamp before started_us.
 */
akn_err_t deauth_ctrl_tick(deauth_ctrl_t *c, uint64_t now_us, deauth_tx_fn tx, void *ctx);

/*
 * Stop at now_us with reason (DEAUTH_STOP_NONE is treated as USER). RUNNING
 * -> STOPPED with the counters updated to now_us; CONFIRMED -> IDLE with no
 * frame ever sent. Returns true when the state changed, false otherwise.
 */
bool deauth_ctrl_stop(deauth_ctrl_t *c, uint64_t now_us, deauth_stop_reason_t reason);

/* deauth_ctrl_stop(..., DEAUTH_STOP_USER). */
bool deauth_ctrl_stop_user(deauth_ctrl_t *c, uint64_t now_us);

/* Back to IDLE with counters and configuration cleared. */
void deauth_ctrl_reset(deauth_ctrl_t *c);

/* Static labels, never NULL: "idle"/"confirmed"/"running"/"stopped",
 * "none"/"done"/"user"/"error"/"timeout", "deauth"/"disassoc"/"unknown". */
const char *deauth_state_str(deauth_state_t state);
const char *deauth_stop_reason_str(deauth_stop_reason_t reason);
const char *deauth_kind_str(deauth_kind_t kind);
