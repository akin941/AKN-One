/*
 * conn_flood_ctrl.c — pure BLE connection-flood controller
 * (conn_flood_ctrl.h, TASKS.md AKN-0024, ADR-0073). No ESP-IDF header, no
 * clock, no radio call: timestamps come from the caller, the attempt/cancel
 * port hooks are callbacks and the asynchronous result is reported back.
 */
#include "conn_flood_ctrl.h"

#include <string.h>

akn_err_t conn_flood_policy_apply(const conn_flood_request_t *req, conn_flood_effective_t *out)
{
    if (req == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (req->interval_ms == 0u || req->timeout_ms == 0u || req->duration_ms == 0u ||
        req->max_attempts == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    uint16_t interval = req->interval_ms;
    if (interval < CONN_FLOOD_MIN_INTERVAL_MS) {
        interval = CONN_FLOOD_MIN_INTERVAL_MS;
    } else if (interval > CONN_FLOOD_MAX_INTERVAL_MS) {
        interval = CONN_FLOOD_MAX_INTERVAL_MS;
    }
    uint16_t timeout = req->timeout_ms;
    if (timeout < CONN_FLOOD_MIN_TIMEOUT_MS) {
        timeout = CONN_FLOOD_MIN_TIMEOUT_MS;
    } else if (timeout > CONN_FLOOD_MAX_TIMEOUT_MS) {
        timeout = CONN_FLOOD_MAX_TIMEOUT_MS;
    }
    uint32_t duration = req->duration_ms;
    if (duration < CONN_FLOOD_MIN_DURATION_MS) {
        duration = CONN_FLOOD_MIN_DURATION_MS;
    } else if (duration > CONN_FLOOD_MAX_DURATION_MS) {
        duration = CONN_FLOOD_MAX_DURATION_MS;
    }
    uint8_t attempts = req->max_attempts;
    if (attempts > CONN_FLOOD_MAX_ATTEMPTS) {
        attempts = CONN_FLOOD_MAX_ATTEMPTS;
    }
    out->interval_ms = interval;
    out->timeout_ms = timeout;
    out->duration_ms = duration;
    out->max_attempts = attempts;
    return AKN_OK;
}

void conn_flood_ctrl_init(conn_flood_ctrl_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
        c->state = CONN_FLOOD_STATE_IDLE;
        c->stop_reason = CONN_FLOOD_STOP_NONE;
        ble_radio_arbiter_init(&c->radio);
    }
}

void conn_flood_ctrl_reset(conn_flood_ctrl_t *c)
{
    conn_flood_ctrl_init(c);
}

static bool addr_is_zero(const uint8_t addr[6])
{
    for (size_t i = 0u; i < 6u; i++) {
        if (addr[i] != 0u) {
            return false;
        }
    }
    return true;
}

akn_err_t conn_flood_ctrl_confirm(conn_flood_ctrl_t *c, const conn_flood_request_t *req)
{
    if (c == NULL || req == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state == CONN_FLOOD_STATE_CONFIRMED || c->state == CONN_FLOOD_STATE_RUNNING) {
        return AKN_ERR_STATE;
    }
    if (addr_is_zero(req->addr) || req->addr_type > 3u) {
        return AKN_ERR_INVALID_ARG;
    }
    conn_flood_effective_t eff;
    akn_err_t err = conn_flood_policy_apply(req, &eff);
    if (err != AKN_OK) {
        return err;
    }
    /* Keep the arbiter and its rate history: cool-down/start limits span runs. */
    c->cfg = *req;
    c->eff = eff;
    c->stop_reason = CONN_FLOOD_STOP_NONE;
    c->started_us = 0u;
    c->next_due_us = 0u;
    c->deadline_us = 0u;
    c->attempt_deadline_us = 0u;
    c->last_tick_us = 0u;
    c->attempt_active = false;
    c->attempt_fn = NULL;
    c->cancel_fn = NULL;
    c->ctx = NULL;
    c->attempts = 0u;
    c->connected = 0u;
    c->errors = 0u;
    c->elapsed_ms = 0u;
    c->remaining_ms = eff.duration_ms;
    c->state = CONN_FLOOD_STATE_CONFIRMED;
    return AKN_OK;
}

akn_err_t conn_flood_ctrl_start(conn_flood_ctrl_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != CONN_FLOOD_STATE_CONFIRMED) {
        return AKN_ERR_STATE;
    }
    akn_err_t err = ble_radio_connect_begin(&c->radio);
    if (err != AKN_OK) {
        return err;
    }
    uint64_t gap_us = (uint64_t)CONN_FLOOD_MIN_RESTART_GAP_MS * 1000u;
    if (c->started_once && now_us >= c->last_stop_us && now_us - c->last_stop_us < gap_us) {
        ble_radio_connect_end(&c->radio);
        return AKN_ERR_BUSY;
    }
    uint64_t window_us = (uint64_t)CONN_FLOOD_START_WINDOW_MS * 1000u;
    if (!c->rate_window_valid) {
        c->rate_window_valid = true;
        c->rate_window_start_us = now_us;
        c->rate_starts = 0u;
    } else if (now_us >= c->rate_window_start_us &&
               now_us - c->rate_window_start_us >= window_us) {
        c->rate_window_start_us = now_us;
        c->rate_starts = 0u;
    }
    if (c->rate_starts >= CONN_FLOOD_MAX_STARTS) {
        ble_radio_connect_end(&c->radio);
        return AKN_ERR_BUSY;
    }
    c->state = CONN_FLOOD_STATE_RUNNING;
    c->stop_reason = CONN_FLOOD_STOP_NONE;
    c->started_us = now_us;
    c->next_due_us = now_us;
    c->deadline_us = now_us + (uint64_t)c->eff.duration_ms * 1000u;
    c->attempt_deadline_us = 0u;
    c->last_tick_us = now_us;
    c->attempt_active = false;
    c->attempt_fn = NULL;
    c->cancel_fn = NULL;
    c->ctx = NULL;
    c->attempts = 0u;
    c->connected = 0u;
    c->errors = 0u;
    c->elapsed_ms = 0u;
    c->remaining_ms = c->eff.duration_ms;
    c->started_once = true;
    c->rate_starts++;
    return AKN_OK;
}

static void stop_with(conn_flood_ctrl_t *c, uint64_t now_us, conn_flood_stop_reason_t reason)
{
    uint64_t elapsed_us = now_us >= c->started_us ? now_us - c->started_us : 0u;
    uint64_t duration_us = (uint64_t)c->eff.duration_ms * 1000u;
    if (elapsed_us > duration_us) {
        elapsed_us = duration_us;
    }
    c->elapsed_ms = (uint32_t)(elapsed_us / 1000u);
    c->remaining_ms = c->eff.duration_ms - c->elapsed_ms;
    c->last_tick_us = now_us;
    if (c->attempt_active) {
        c->attempt_active = false;
        if (c->cancel_fn != NULL) {
            c->cancel_fn(c->ctx);
        }
    }
    c->stop_reason = reason;
    c->state = CONN_FLOOD_STATE_STOPPED;
    ble_radio_connect_end(&c->radio);
    c->last_stop_us = now_us;
}

akn_err_t conn_flood_ctrl_tick(conn_flood_ctrl_t *c, uint64_t now_us,
                               conn_flood_attempt_fn attempt, conn_flood_cancel_fn cancel,
                               void *ctx)
{
    if (c == NULL || attempt == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != CONN_FLOOD_STATE_RUNNING) {
        return AKN_ERR_STATE;
    }
    if (now_us < c->started_us) {
        return AKN_ERR_INVALID_ARG;
    }

    uint64_t elapsed_us = now_us - c->started_us;
    uint64_t duration_us = (uint64_t)c->eff.duration_ms * 1000u;
    if (elapsed_us >= duration_us) {
        bool stalled = elapsed_us > duration_us + (uint64_t)CONN_FLOOD_TIMEOUT_GRACE_MS * 1000u;
        stop_with(c, now_us, stalled ? CONN_FLOOD_STOP_TIMEOUT : CONN_FLOOD_STOP_DONE);
        return AKN_OK;
    }

    c->last_tick_us = now_us;
    c->elapsed_ms = (uint32_t)(elapsed_us / 1000u);
    c->remaining_ms = (uint32_t)((duration_us - elapsed_us) / 1000u);

    if (c->attempt_active) {
        if (now_us < c->attempt_deadline_us) {
            return AKN_OK; /* waiting for the port's result callback */
        }
        /* The port never answered within the configured connect timeout. */
        c->errors++;
        c->attempt_active = false;
        if (c->cancel_fn != NULL) {
            c->cancel_fn(c->ctx);
        }
        c->next_due_us = now_us + (uint64_t)c->eff.interval_ms * 1000u;
    }

    if (c->attempts >= c->eff.max_attempts) {
        stop_with(c, now_us, CONN_FLOOD_STOP_DONE);
        return AKN_OK;
    }

    if (now_us >= c->next_due_us) {
        c->attempt_fn = attempt;
        c->cancel_fn = cancel;
        c->ctx = ctx;
        akn_err_t err = attempt(ctx, c->cfg.addr, c->cfg.addr_type, c->eff.timeout_ms);
        if (err != AKN_OK) {
            c->errors++;
            stop_with(c, now_us, CONN_FLOOD_STOP_ERROR);
            return err;
        }
        c->attempts++;
        c->attempt_active = true;
        uint64_t timeout_us = (uint64_t)c->eff.timeout_ms * 1000u;
        c->attempt_deadline_us = now_us + timeout_us;
        c->next_due_us = c->attempt_deadline_us; /* result reschedules */
    }
    return AKN_OK;
}

akn_err_t conn_flood_ctrl_result(conn_flood_ctrl_t *c, uint64_t now_us,
                                 conn_flood_result_t result)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != CONN_FLOOD_STATE_RUNNING || !c->attempt_active) {
        return AKN_ERR_STATE;
    }
    if (now_us < c->started_us) {
        return AKN_ERR_INVALID_ARG;
    }
    if (result != CONN_FLOOD_RESULT_CONNECTED && result != CONN_FLOOD_RESULT_FAILED &&
        result != CONN_FLOOD_RESULT_TIMEOUT) {
        return AKN_ERR_INVALID_ARG;
    }

    c->attempt_active = false;
    if (result == CONN_FLOOD_RESULT_CONNECTED) {
        c->connected++;
    } else {
        c->errors++;
    }

    uint64_t elapsed_us = now_us - c->started_us;
    uint64_t duration_us = (uint64_t)c->eff.duration_ms * 1000u;
    if (elapsed_us >= duration_us) {
        stop_with(c, now_us, CONN_FLOOD_STOP_DONE);
        return AKN_OK;
    }
    if (c->attempts >= c->eff.max_attempts) {
        stop_with(c, now_us, CONN_FLOOD_STOP_DONE);
        return AKN_OK;
    }
    c->next_due_us = now_us + (uint64_t)c->eff.interval_ms * 1000u;
    c->last_tick_us = now_us;
    c->elapsed_ms = (uint32_t)(elapsed_us / 1000u);
    c->remaining_ms = (uint32_t)((duration_us - elapsed_us) / 1000u);
    return AKN_OK;
}

bool conn_flood_ctrl_stop(conn_flood_ctrl_t *c, uint64_t now_us, conn_flood_stop_reason_t reason)
{
    if (c == NULL) {
        return false;
    }
    if (c->state == CONN_FLOOD_STATE_CONFIRMED) {
        c->state = CONN_FLOOD_STATE_IDLE;
        c->stop_reason = CONN_FLOOD_STOP_NONE;
        return true;
    }
    if (c->state != CONN_FLOOD_STATE_RUNNING) {
        return false;
    }
    if (reason == CONN_FLOOD_STOP_NONE) {
        reason = CONN_FLOOD_STOP_USER;
    }
    stop_with(c, now_us, reason);
    return true;
}

bool conn_flood_ctrl_stop_user(conn_flood_ctrl_t *c, uint64_t now_us)
{
    return conn_flood_ctrl_stop(c, now_us, CONN_FLOOD_STOP_USER);
}

akn_err_t conn_flood_ctrl_scan_begin(conn_flood_ctrl_t *c)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return ble_radio_scan_begin(&c->radio);
}

void conn_flood_ctrl_scan_end(conn_flood_ctrl_t *c)
{
    if (c != NULL) {
        ble_radio_scan_end(&c->radio);
    }
}

ble_radio_mode_t conn_flood_ctrl_radio_mode(const conn_flood_ctrl_t *c)
{
    return c == NULL ? BLE_RADIO_IDLE : ble_radio_mode(&c->radio);
}

const char *conn_flood_state_str(conn_flood_state_t state)
{
    switch (state) {
        case CONN_FLOOD_STATE_IDLE:
            return "idle";
        case CONN_FLOOD_STATE_CONFIRMED:
            return "confirmed";
        case CONN_FLOOD_STATE_RUNNING:
            return "running";
        case CONN_FLOOD_STATE_STOPPED:
            return "stopped";
    }
    return "?";
}

const char *conn_flood_stop_reason_str(conn_flood_stop_reason_t reason)
{
    switch (reason) {
        case CONN_FLOOD_STOP_NONE:
            return "none";
        case CONN_FLOOD_STOP_DONE:
            return "done";
        case CONN_FLOOD_STOP_USER:
            return "user";
        case CONN_FLOOD_STOP_TIMEOUT:
            return "timeout";
        case CONN_FLOOD_STOP_ERROR:
            return "error";
    }
    return "?";
}

const char *conn_flood_result_str(conn_flood_result_t result)
{
    switch (result) {
        case CONN_FLOOD_RESULT_NONE:
            return "none";
        case CONN_FLOOD_RESULT_CONNECTED:
            return "connected";
        case CONN_FLOOD_RESULT_FAILED:
            return "failed";
        case CONN_FLOOD_RESULT_TIMEOUT:
            return "timeout";
    }
    return "?";
}
