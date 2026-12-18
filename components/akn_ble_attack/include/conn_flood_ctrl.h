/*
 * conn_flood_ctrl.h — pure BLE connection-flood controller (TASKS.md
 * AKN-0024, ADR-0073). One explicitly owned target address, bounded attempt
 * interval, connect timeout, duration and attempt budget, with the same
 * strict policy spirit as adv_policy: requests are clamped into fixed limits,
 * a start-rate/cooldown window applies across runs, and the controller never
 * touches a radio or a clock.
 *
 * The controller owns the connection side of the shared radio arbiter: scan,
 * advertising or another connection refuses the run, and a running flood
 * refuses scan/adv/connect starts. Time comes from the caller (microseconds)
 * and the port is reached through two callbacks supplied to tick(): an
 * attempt launcher and a cancel hook used on stop/duration/attempt timeout.
 * The asynchronous result is reported back through
 * conn_flood_ctrl_result().
 *
 * State machine:
 *   IDLE --confirm()--> CONFIRMED --start()--> RUNNING
 *   RUNNING --tick() at duration--> STOPPED(done)
 *   RUNNING --tick() past duration + grace--> STOPPED(timeout)
 *   RUNNING --attempts reach max--> STOPPED(done)
 *   RUNNING --attempt/result error--> STOPPED(error)
 *   RUNNING --stop()/stop_user()--> STOPPED(user)
 *   CONFIRMED --stop()--> IDLE
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_ble_attack.h"
#include "akn_err.h"

/* Fixed policy bounds (no runtime tunable). */
#define CONN_FLOOD_MIN_INTERVAL_MS 500u
#define CONN_FLOOD_MAX_INTERVAL_MS 3000u
#define CONN_FLOOD_MIN_TIMEOUT_MS  1000u
#define CONN_FLOOD_MAX_TIMEOUT_MS  5000u
#define CONN_FLOOD_MIN_DURATION_MS 1000u
#define CONN_FLOOD_MAX_DURATION_MS AKN_BLE_ADV_MAX_DURATION_MS
#define CONN_FLOOD_MAX_ATTEMPTS    60u

/* Start-rate and cool-down limits, matching the advertising policy. */
#define CONN_FLOOD_MAX_STARTS        8u
#define CONN_FLOOD_START_WINDOW_MS   AKN_BLE_ADV_START_WINDOW_MS
#define CONN_FLOOD_MIN_RESTART_GAP_MS AKN_BLE_ADV_MIN_RESTART_GAP_MS

/* A tick this late past the duration is reported as timeout instead of done. */
#define CONN_FLOOD_TIMEOUT_GRACE_MS 1000u

typedef enum {
    CONN_FLOOD_STATE_IDLE = 0,
    CONN_FLOOD_STATE_CONFIRMED,
    CONN_FLOOD_STATE_RUNNING,
    CONN_FLOOD_STATE_STOPPED,
} conn_flood_state_t;

typedef enum {
    CONN_FLOOD_STOP_NONE = 0,
    CONN_FLOOD_STOP_DONE,
    CONN_FLOOD_STOP_USER,
    CONN_FLOOD_STOP_TIMEOUT,
    CONN_FLOOD_STOP_ERROR,
} conn_flood_stop_reason_t;

typedef enum {
    CONN_FLOOD_RESULT_NONE = 0,
    CONN_FLOOD_RESULT_CONNECTED,
    CONN_FLOOD_RESULT_FAILED,
    CONN_FLOOD_RESULT_TIMEOUT,
} conn_flood_result_t;

/* Requested run: one owned device (addr/addr_type) plus bounded parameters. */
typedef struct {
    uint8_t addr[6];      /* NimBLE little-endian address bytes */
    uint8_t addr_type;    /* 0 public, 1 random, 2/3 resolved/identity */
    uint16_t interval_ms; /* time between attempt starts, 500..3000 */
    uint16_t timeout_ms;  /* per-attempt connect timeout, 1000..5000 */
    uint32_t duration_ms; /* whole run, 1000..60000 */
    uint8_t max_attempts; /* 1..60 */
} conn_flood_request_t;

typedef struct {
    uint16_t interval_ms;
    uint16_t timeout_ms;
    uint32_t duration_ms;
    uint8_t max_attempts;
} conn_flood_effective_t;

/*
 * Clamp req into the fixed limits. AKN_ERR_INVALID_ARG for a NULL pointer or
 * any zero field; the target address is validated by confirm().
 */
akn_err_t conn_flood_policy_apply(const conn_flood_request_t *req, conn_flood_effective_t *out);

/* Launches one connection attempt; non-OK stops the run with ERROR. */
typedef akn_err_t (*conn_flood_attempt_fn)(void *ctx, const uint8_t addr[6], uint8_t addr_type,
                                           uint32_t timeout_ms);

/* Cancels the active attempt/link on stop, attempt timeout or duration end. */
typedef void (*conn_flood_cancel_fn)(void *ctx);

typedef struct {
    conn_flood_state_t state;
    conn_flood_stop_reason_t stop_reason;
    conn_flood_request_t cfg;
    conn_flood_effective_t eff;
    ble_radio_arbiter_t radio; /* scan/adv/connect ownership, preserved across runs */
    uint64_t started_us;
    uint64_t next_due_us;
    uint64_t deadline_us;
    uint64_t attempt_deadline_us;
    uint64_t last_tick_us;
    bool attempt_active;
    conn_flood_attempt_fn attempt_fn;
    conn_flood_cancel_fn cancel_fn;
    void *ctx;
    uint32_t attempts;   /* attempts launched (callback accepted) */
    uint32_t connected;  /* attempts that completed a link */
    uint32_t errors;     /* failed/timeout results, attempt timeouts and launch failures */
    uint32_t elapsed_ms;
    uint32_t remaining_ms;
    bool started_once;
    uint64_t last_stop_us;
    bool rate_window_valid;
    uint64_t rate_window_start_us;
    uint8_t rate_starts;
} conn_flood_ctrl_t;

/* Zero the controller and its arbiter into IDLE. */
void conn_flood_ctrl_init(conn_flood_ctrl_t *c);

/*
 * Validate the target (non-zero address, addr_type 0..3) and request (clamped
 * by policy) and arm a run: IDLE/STOPPED -> CONFIRMED. The arbiter and rate
 * history are preserved across runs. AKN_ERR_STATE while already
 * CONFIRMED/RUNNING; AKN_ERR_INVALID_ARG for bad input.
 */
akn_err_t conn_flood_ctrl_confirm(conn_flood_ctrl_t *c, const conn_flood_request_t *req);

/*
 * CONFIRMED -> RUNNING at now_us. Takes the radio for the connection side of
 * the arbiter; AKN_ERR_BUSY while scanning/advertising/connected, during the
 * restart cool-down or when the start window is exhausted (state stays
 * CONFIRMED). The first attempt is due on the first tick at/after now_us.
 */
akn_err_t conn_flood_ctrl_start(conn_flood_ctrl_t *c, uint64_t now_us);

/*
 * Advance to now_us: finish at the duration (DONE, or TIMEOUT past the
 * grace), cancel and count an attempt that passed its own timeout, and launch
 * a new attempt through attempt() when due. Returns AKN_OK while running or
 * after a normal stop; the attempt callback's error after a launch failure
 * (state STOPPED, reason ERROR); AKN_ERR_STATE when not RUNNING;
 * AKN_ERR_INVALID_ARG for NULL attempt callback or a timestamp before start.
 */
akn_err_t conn_flood_ctrl_tick(conn_flood_ctrl_t *c, uint64_t now_us,
                               conn_flood_attempt_fn attempt, conn_flood_cancel_fn cancel,
                               void *ctx);

/*
 * Report the asynchronous result of the active attempt at now_us: a connected
 * link increments connected, failed/timeout increments errors, and the next
 * attempt is scheduled interval_ms later (or the run stops DONE once the
 * attempt budget is spent). AKN_ERR_STATE when not RUNNING or no attempt is
 * active; AKN_ERR_INVALID_ARG for a bad result or timestamp.
 */
akn_err_t conn_flood_ctrl_result(conn_flood_ctrl_t *c, uint64_t now_us,
                                 conn_flood_result_t result);

/* Stop at now_us (NONE is treated as USER). Cancels an active attempt through
 * the stored cancel hook, releases the arbiter and updates rate history. */
bool conn_flood_ctrl_stop(conn_flood_ctrl_t *c, uint64_t now_us, conn_flood_stop_reason_t reason);

bool conn_flood_ctrl_stop_user(conn_flood_ctrl_t *c, uint64_t now_us);

/* Back to IDLE with counters, configuration and rate history cleared. */
void conn_flood_ctrl_reset(conn_flood_ctrl_t *c);

/* Scan ownership on the same arbiter (refused while a connection owns it). */
akn_err_t conn_flood_ctrl_scan_begin(conn_flood_ctrl_t *c);
void conn_flood_ctrl_scan_end(conn_flood_ctrl_t *c);

/* Current radio owner (IDLE/SCAN/ADV/CONNECT). */
ble_radio_mode_t conn_flood_ctrl_radio_mode(const conn_flood_ctrl_t *c);

/* Static labels, never NULL. */
const char *conn_flood_state_str(conn_flood_state_t state);
const char *conn_flood_stop_reason_str(conn_flood_stop_reason_t reason);
const char *conn_flood_result_str(conn_flood_result_t result);
