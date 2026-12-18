/*
 * wps_pin.h — pure WPS PIN checksum, split-PIN candidate space and
 * lockout/backoff state machine (TASKS.md AKN-0027, ADR-0075). No ESP-IDF
 * header, no crypto, no clock and no I/O: timestamps come from the caller
 * (now_us) and each candidate is handed to a caller-supplied send callback.
 *
 * Candidate space (split-PIN / Pixie-free brute force layout used by the
 * host core):
 *   phase FIRST  : digits 1..4 = 0000..9999, digits 5..7 = "000", digit 8 =
 *                  checksum -> 10,000 candidates;
 *   phase SECOND : after the first half is confirmed, digits 1..4 stay fixed,
 *                  digits 5..7 = 000..999, digit 8 = checksum -> 1,000
 *                  candidates.
 * Each tick presents at most one candidate. Failures accumulate; after
 * max_failures consecutive rejections the scanner enters BACKOFF for
 * backoff_base_ms * lockout_count (default 30 s, 60 s, 90 s, ...), then
 * resumes ITERATE. If lockout_count would exceed max_lockouts the scanner
 * enters LOCKED. State diagram:
 *   IDLE --start()--> ITERATE
 *   ITERATE --failure sequence--> BACKOFF --tick() after deadline--> ITERATE
 *   ITERATE/BACKOFF --lockout limit exceeded or AP lockout--> LOCKED
 *   ITERATE --first half confirmed--> SECOND phase ITERATE
 *   ITERATE --full PIN confirmed--> DONE (found)
 *   ITERATE --candidate space exhausted--> DONE (exhausted)
 *   any state --stop()--> STOPPED; STOPPED --resume()--> ITERATE/BACKOFF
 *   any state --restart()--> ITERATE at candidate 0 (fresh counters)
 *   callback WPS_SEND_ERROR--> ERROR
 *
 * The PIN is never logged by this core; only states and counters are held.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define WPS_PIN_LEN              8u
#define WPS_PIN_FIRST_LEN        4u
#define WPS_PIN_CHECK_INPUT      7u
#define WPS_PIN_CHECK_WEIGHTS_0  3u
#define WPS_PIN_CHECK_WEIGHTS_1  1u

#define WPS_SCAN_FIRST_CANDIDATES   10000u
#define WPS_SCAN_SECOND_CANDIDATES  1000u
#define WPS_SCAN_TOTAL_CANDIDATES   (WPS_SCAN_FIRST_CANDIDATES + WPS_SCAN_SECOND_CANDIDATES)

#define WPS_SCAN_MAX_FAILURES_MIN   1u
#define WPS_SCAN_MAX_FAILURES_MAX   10u
#define WPS_SCAN_DEFAULT_MAX_FAILURES 3u
#define WPS_SCAN_MAX_LOCKOUTS_MIN   1u
#define WPS_SCAN_MAX_LOCKOUTS_MAX   10u
#define WPS_SCAN_DEFAULT_MAX_LOCKOUTS 3u
#define WPS_SCAN_BACKOFF_BASE_MIN_MS 1u
#define WPS_SCAN_BACKOFF_BASE_MAX_MS 3600000u
#define WPS_SCAN_DEFAULT_BACKOFF_BASE_MS 30000u /* 30 s * lockout_count */

typedef enum {
    WPS_SCAN_IDLE = 0,
    WPS_SCAN_ITERATE,
    WPS_SCAN_BACKOFF,
    WPS_SCAN_LOCKED,
    WPS_SCAN_DONE,
    WPS_SCAN_STOPPED,
    WPS_SCAN_ERROR,
} wps_scan_state_t;

typedef enum {
    WPS_SCAN_PHASE_FIRST = 0,
    WPS_SCAN_PHASE_SECOND,
} wps_scan_phase_t;

typedef enum {
    WPS_SCAN_STOP_NONE = 0,
    WPS_SCAN_STOP_FOUND,
    WPS_SCAN_STOP_EXHAUSTED,
    WPS_SCAN_STOP_USER,
    WPS_SCAN_STOP_LOCKED,
    WPS_SCAN_STOP_AP_LOCKED,
    WPS_SCAN_STOP_ERROR,
} wps_scan_stop_reason_t;

/* Result of presenting one candidate to the transport/AP under test.
 * HALF_FOUND is the split-PIN signal that the first 4 digits are correct and
 * the scan should continue with the second half; it is only valid in the
 * FIRST phase. */
typedef enum {
    WPS_SEND_FAILED = 0,
    WPS_SEND_HALF_FOUND,
    WPS_SEND_FOUND,
    WPS_SEND_ERROR,
} wps_send_result_t;

typedef struct {
    uint8_t max_failures;   /* 1..10, default 3 */
    uint8_t max_lockouts;   /* 1..10, default 3 */
    uint32_t backoff_base_ms; /* 1..3600000, default 30000 */
} wps_scan_cfg_t;

typedef wps_send_result_t (*wps_send_fn)(void *ctx, const char *pin,
                                         wps_scan_phase_t phase, uint32_t index);

typedef struct {
    wps_scan_cfg_t cfg;
    wps_scan_state_t state;
    wps_scan_stop_reason_t stop_reason;
    wps_scan_phase_t phase;
    uint32_t index;             /* next candidate index inside the phase */
    uint32_t first_half;        /* 0..9999 selected first-half value */
    uint64_t started_us;
    uint64_t last_update_us;
    uint64_t elapsed_us;
    uint64_t backoff_until_us;
    uint8_t consecutive_failures;
    uint8_t lockout_count;
    uint32_t backoff_count;
    uint32_t attempted;         /* candidates built/evaluated */
    uint32_t sent;              /* send-callback invocations */
    bool have_found_pin;
    char found_pin[WPS_PIN_LEN + 1u];
} wps_scan_t;

/*
 * PIN checksum: digit 8 = (10 - (sum(d_i * w_i) mod 10)) mod 10 with weights
 * 3,1,3,1,3,1,3 for digits 1..7. Returns AKN_OK and 0..9 in *check;
 * AKN_ERR_INVALID_ARG for NULL or a digit outside 0..9.
 */
akn_err_t akn_wps_pin_checksum(const uint8_t digits[WPS_PIN_CHECK_INPUT], uint8_t *check);

/* Format 7 digits + computed checksum into out[9] (NUL-terminated). */
akn_err_t wps_pin_from_digits(const uint8_t digits[WPS_PIN_CHECK_INPUT],
                              char out[WPS_PIN_LEN + 1u]);

/*
 * Validate an 8-character PIN string: len must be exactly 8, every byte an
 * ASCII digit, and the last digit must equal the checksum of the first 7.
 * *out_trivial (optional) is true when all 8 digits are identical (e.g.
 * "00000000", "11111111"): the checksum is valid but the PIN is trivial; the
 * caller decides whether to accept or reject such PINs. Returns AKN_OK or
 * AKN_ERR_INVALID_ARG.
 */
akn_err_t wps_pin_validate(const char *pin, size_t len, bool *out_trivial);

/* Deterministic candidate formatting for host tests and the scanner. */
akn_err_t wps_pin_candidate_first(uint32_t index, char out[WPS_PIN_LEN + 1u]);
akn_err_t wps_pin_candidate_second(uint32_t first_half, uint32_t index,
                                   char out[WPS_PIN_LEN + 1u]);

/* Fill cfg with the documented defaults. */
void wps_scan_cfg_default(wps_scan_cfg_t *cfg);

/* AKN_OK when all bounds are inside their documented ranges. */
akn_err_t wps_scan_cfg_validate(const wps_scan_cfg_t *cfg);

/* Zero into IDLE with the default configuration. */
void wps_scan_init(wps_scan_t *s);

/*
 * Validate cfg (NULL uses the defaults) and arm IDLE -> ITERATE at now_us
 * with counters and candidate state zeroed. AKN_ERR_INVALID_ARG for a NULL
 * scanner or invalid cfg; AKN_ERR_STATE unless IDLE.
 */
akn_err_t wps_scan_start(wps_scan_t *s, const wps_scan_cfg_t *cfg, uint64_t now_us);

/*
 * Advance to now_us. While BACKOFF no callback is invoked until the deadline;
 * once it passes (or while ITERATE) exactly one candidate is presented to
 * send(ctx, pin, phase, index). Returns AKN_OK on progress/state change,
 * AKN_ERR_INVALID_ARG for NULL scanner/callback or a timestamp going
 * backwards, AKN_ERR_STATE when not ITERATE/BACKOFF, and AKN_ERR_IO when the
 * callback returned WPS_SEND_ERROR (state becomes ERROR).
 */
akn_err_t wps_scan_tick(wps_scan_t *s, uint64_t now_us, wps_send_fn send, void *ctx);

/* Stop from any state: STOPPED with reason USER; candidate/counters are kept
 * for resume. Elapsed time is frozen for an active iterate/backoff. */
void wps_scan_stop(wps_scan_t *s, uint64_t now_us);

/* Continue from STOPPED only: ITERATE if the backoff elapsed, otherwise
 * BACKOFF until backoff_until_us. Keeps counters and progress. */
akn_err_t wps_scan_resume(wps_scan_t *s, uint64_t now_us);

/* Reset progress/counters/lockouts and enter ITERATE at candidate 0 from any
 * state, keeping the configured policy. */
akn_err_t wps_scan_restart(wps_scan_t *s, uint64_t now_us);

/* AP-initiated lockout signal: active ITERATE/BACKOFF -> LOCKED with reason
 * AP_LOCKED. AKN_ERR_STATE when idle or already terminal/stopped. */
akn_err_t wps_scan_ap_lockout(wps_scan_t *s, uint64_t now_us);

uint64_t wps_scan_elapsed_ms(const wps_scan_t *s);
const char *wps_scan_state_str(wps_scan_state_t state);
const char *wps_scan_stop_reason_str(wps_scan_stop_reason_t reason);
