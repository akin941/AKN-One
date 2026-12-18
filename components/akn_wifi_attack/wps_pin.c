/*
 * wps_pin.c — pure WPS PIN checksum, split-PIN candidates and lockout/backoff
 * scanner (wps_pin.h, TASKS.md AKN-0027, ADR-0075). No ESP-IDF header, no
 * clock, no crypto and no I/O; every transition and candidate is host-tested.
 */
#include "wps_pin.h"

#include <string.h>

static const uint8_t k_weights[WPS_PIN_CHECK_INPUT] = {3u, 1u, 3u, 1u, 3u, 1u, 3u};

static akn_err_t format_digits(const uint8_t digits[WPS_PIN_CHECK_INPUT],
                               char out[WPS_PIN_LEN + 1u])
{
    if (digits == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t check = 0u;
    akn_err_t err = akn_wps_pin_checksum(digits, &check);
    if (err != AKN_OK) {
        return err;
    }
    for (size_t i = 0u; i < WPS_PIN_CHECK_INPUT; i++) {
        out[i] = (char)('0' + digits[i]);
    }
    out[WPS_PIN_CHECK_INPUT] = (char)('0' + check);
    out[WPS_PIN_LEN] = '\0';
    return AKN_OK;
}

akn_err_t akn_wps_pin_checksum(const uint8_t digits[WPS_PIN_CHECK_INPUT], uint8_t *check)
{
    if (digits == NULL || check == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t sum = 0u;
    for (size_t i = 0u; i < WPS_PIN_CHECK_INPUT; i++) {
        if (digits[i] > 9u) {
            return AKN_ERR_INVALID_ARG;
        }
        sum += (uint32_t)digits[i] * (uint32_t)k_weights[i];
    }
    *check = (uint8_t)((10u - (sum % 10u)) % 10u);
    return AKN_OK;
}

akn_err_t wps_pin_from_digits(const uint8_t digits[WPS_PIN_CHECK_INPUT],
                              char out[WPS_PIN_LEN + 1u])
{
    return format_digits(digits, out);
}

akn_err_t wps_pin_validate(const char *pin, size_t len, bool *out_trivial)
{
    if (pin == NULL || len != WPS_PIN_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t digits[WPS_PIN_CHECK_INPUT];
    for (size_t i = 0u; i < WPS_PIN_LEN; i++) {
        if (pin[i] < '0' || pin[i] > '9') {
            return AKN_ERR_INVALID_ARG;
        }
        if (i < WPS_PIN_CHECK_INPUT) {
            digits[i] = (uint8_t)(pin[i] - '0');
        }
    }
    uint8_t check = 0u;
    if (akn_wps_pin_checksum(digits, &check) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if ((uint8_t)(pin[WPS_PIN_CHECK_INPUT] - '0') != check) {
        return AKN_ERR_INVALID_ARG;
    }
    if (out_trivial != NULL) {
        bool same = true;
        for (size_t i = 1u; i < WPS_PIN_LEN; i++) {
            if (pin[i] != pin[0]) {
                same = false;
                break;
            }
        }
        *out_trivial = same;
    }
    return AKN_OK;
}

akn_err_t wps_pin_candidate_first(uint32_t index, char out[WPS_PIN_LEN + 1u])
{
    if (out == NULL || index >= WPS_SCAN_FIRST_CANDIDATES) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t digits[WPS_PIN_CHECK_INPUT];
    digits[0] = (uint8_t)((index / 1000u) % 10u);
    digits[1] = (uint8_t)((index / 100u) % 10u);
    digits[2] = (uint8_t)((index / 10u) % 10u);
    digits[3] = (uint8_t)(index % 10u);
    digits[4] = 0u;
    digits[5] = 0u;
    digits[6] = 0u;
    return format_digits(digits, out);
}

akn_err_t wps_pin_candidate_second(uint32_t first_half, uint32_t index,
                                   char out[WPS_PIN_LEN + 1u])
{
    if (out == NULL || first_half >= WPS_SCAN_FIRST_CANDIDATES ||
        index >= WPS_SCAN_SECOND_CANDIDATES) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t digits[WPS_PIN_CHECK_INPUT];
    digits[0] = (uint8_t)((first_half / 1000u) % 10u);
    digits[1] = (uint8_t)((first_half / 100u) % 10u);
    digits[2] = (uint8_t)((first_half / 10u) % 10u);
    digits[3] = (uint8_t)(first_half % 10u);
    digits[4] = (uint8_t)((index / 100u) % 10u);
    digits[5] = (uint8_t)((index / 10u) % 10u);
    digits[6] = (uint8_t)(index % 10u);
    return format_digits(digits, out);
}

void wps_scan_cfg_default(wps_scan_cfg_t *cfg)
{
    if (cfg == NULL) {
        return;
    }
    cfg->max_failures = WPS_SCAN_DEFAULT_MAX_FAILURES;
    cfg->max_lockouts = WPS_SCAN_DEFAULT_MAX_LOCKOUTS;
    cfg->backoff_base_ms = WPS_SCAN_DEFAULT_BACKOFF_BASE_MS;
}

akn_err_t wps_scan_cfg_validate(const wps_scan_cfg_t *cfg)
{
    if (cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->max_failures < WPS_SCAN_MAX_FAILURES_MIN ||
        cfg->max_failures > WPS_SCAN_MAX_FAILURES_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->max_lockouts < WPS_SCAN_MAX_LOCKOUTS_MIN ||
        cfg->max_lockouts > WPS_SCAN_MAX_LOCKOUTS_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (cfg->backoff_base_ms < WPS_SCAN_BACKOFF_BASE_MIN_MS ||
        cfg->backoff_base_ms > WPS_SCAN_BACKOFF_BASE_MAX_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

void wps_scan_init(wps_scan_t *s)
{
    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof(*s));
    wps_scan_cfg_default(&s->cfg);
    s->state = WPS_SCAN_IDLE;
    s->stop_reason = WPS_SCAN_STOP_NONE;
}

static void reset_progress(wps_scan_t *s)
{
    s->phase = WPS_SCAN_PHASE_FIRST;
    s->index = 0u;
    s->first_half = 0u;
    s->started_us = 0u;
    s->last_update_us = 0u;
    s->elapsed_us = 0u;
    s->backoff_until_us = 0u;
    s->consecutive_failures = 0u;
    s->lockout_count = 0u;
    s->backoff_count = 0u;
    s->attempted = 0u;
    s->sent = 0u;
    s->have_found_pin = false;
    memset(s->found_pin, 0, sizeof(s->found_pin));
}

akn_err_t wps_scan_start(wps_scan_t *s, const wps_scan_cfg_t *cfg, uint64_t now_us)
{
    if (s == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s->state != WPS_SCAN_IDLE) {
        return AKN_ERR_STATE;
    }
    wps_scan_cfg_t chosen;
    if (cfg == NULL) {
        wps_scan_cfg_default(&chosen);
    } else {
        chosen = *cfg;
    }
    if (wps_scan_cfg_validate(&chosen) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    s->cfg = chosen;
    reset_progress(s);
    s->state = WPS_SCAN_ITERATE;
    s->stop_reason = WPS_SCAN_STOP_NONE;
    s->started_us = now_us;
    s->last_update_us = now_us;
    return AKN_OK;
}

static bool is_active(wps_scan_state_t state)
{
    return state == WPS_SCAN_ITERATE || state == WPS_SCAN_BACKOFF;
}

static void update_elapsed(wps_scan_t *s, uint64_t now_us)
{
    if (now_us > s->last_update_us) {
        s->elapsed_us += now_us - s->last_update_us;
        s->last_update_us = now_us;
    }
}

static void enter_backoff_or_locked(wps_scan_t *s, uint64_t now_us)
{
    s->consecutive_failures = 0u;
    s->lockout_count++;
    if (s->lockout_count > s->cfg.max_lockouts) {
        s->state = WPS_SCAN_LOCKED;
        s->stop_reason = WPS_SCAN_STOP_LOCKED;
        return;
    }
    s->state = WPS_SCAN_BACKOFF;
    s->backoff_count++;
    uint64_t dur_us = (uint64_t)s->cfg.backoff_base_ms * (uint64_t)s->lockout_count * 1000u;
    s->backoff_until_us = now_us + dur_us;
}

akn_err_t wps_scan_tick(wps_scan_t *s, uint64_t now_us, wps_send_fn send, void *ctx)
{
    if (s == NULL || send == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!is_active(s->state)) {
        return AKN_ERR_STATE;
    }
    if (now_us < s->last_update_us) {
        return AKN_ERR_INVALID_ARG;
    }
    update_elapsed(s, now_us);

    if (s->state == WPS_SCAN_BACKOFF) {
        if (now_us < s->backoff_until_us) {
            return AKN_OK;
        }
        s->state = WPS_SCAN_ITERATE;
        s->consecutive_failures = 0u;
    }

    char pin[WPS_PIN_LEN + 1u];
    akn_err_t fmt;
    if (s->phase == WPS_SCAN_PHASE_FIRST) {
        if (s->index >= WPS_SCAN_FIRST_CANDIDATES) {
            s->state = WPS_SCAN_DONE;
            s->stop_reason = WPS_SCAN_STOP_EXHAUSTED;
            return AKN_OK;
        }
        fmt = wps_pin_candidate_first(s->index, pin);
    } else {
        if (s->index >= WPS_SCAN_SECOND_CANDIDATES) {
            s->state = WPS_SCAN_DONE;
            s->stop_reason = WPS_SCAN_STOP_EXHAUSTED;
            return AKN_OK;
        }
        fmt = wps_pin_candidate_second(s->first_half, s->index, pin);
    }
    if (fmt != AKN_OK) {
        s->state = WPS_SCAN_ERROR;
        s->stop_reason = WPS_SCAN_STOP_ERROR;
        return fmt;
    }

    s->attempted++;
    s->sent++;
    uint32_t index = s->index;
    wps_scan_phase_t phase = s->phase;
    wps_send_result_t result = send(ctx, pin, phase, index);

    if (result == WPS_SEND_ERROR) {
        s->state = WPS_SCAN_ERROR;
        s->stop_reason = WPS_SCAN_STOP_ERROR;
        return AKN_ERR_IO;
    }
    if (result == WPS_SEND_FOUND) {
        memcpy(s->found_pin, pin, sizeof pin);
        s->have_found_pin = true;
        s->consecutive_failures = 0u;
        s->state = WPS_SCAN_DONE;
        s->stop_reason = WPS_SCAN_STOP_FOUND;
        return AKN_OK;
    }
    if (result == WPS_SEND_HALF_FOUND) {
        if (phase != WPS_SCAN_PHASE_FIRST) {
            s->state = WPS_SCAN_ERROR;
            s->stop_reason = WPS_SCAN_STOP_ERROR;
            return AKN_ERR_IO;
        }
        s->first_half = index;
        s->phase = WPS_SCAN_PHASE_SECOND;
        s->index = 0u;
        s->consecutive_failures = 0u;
        return AKN_OK;
    }

    /* WPS_SEND_FAILED: advance, check exhaustion, then the failure policy. */
    s->consecutive_failures++;
    s->index++;
    if ((s->phase == WPS_SCAN_PHASE_FIRST && s->index >= WPS_SCAN_FIRST_CANDIDATES) ||
        (s->phase == WPS_SCAN_PHASE_SECOND && s->index >= WPS_SCAN_SECOND_CANDIDATES)) {
        s->state = WPS_SCAN_DONE;
        s->stop_reason = WPS_SCAN_STOP_EXHAUSTED;
        return AKN_OK;
    }
    if (s->consecutive_failures >= s->cfg.max_failures) {
        enter_backoff_or_locked(s, now_us);
    }
    return AKN_OK;
}

void wps_scan_stop(wps_scan_t *s, uint64_t now_us)
{
    if (s == NULL) {
        return;
    }
    if (is_active(s->state) && now_us > s->last_update_us) {
        update_elapsed(s, now_us);
    }
    s->state = WPS_SCAN_STOPPED;
    s->stop_reason = WPS_SCAN_STOP_USER;
}

akn_err_t wps_scan_resume(wps_scan_t *s, uint64_t now_us)
{
    if (s == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s->state != WPS_SCAN_STOPPED) {
        return AKN_ERR_STATE;
    }
    if (now_us < s->last_update_us) {
        return AKN_ERR_INVALID_ARG;
    }
    s->last_update_us = now_us;
    s->stop_reason = WPS_SCAN_STOP_NONE;
    s->state = (now_us < s->backoff_until_us) ? WPS_SCAN_BACKOFF : WPS_SCAN_ITERATE;
    return AKN_OK;
}

akn_err_t wps_scan_restart(wps_scan_t *s, uint64_t now_us)
{
    if (s == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    reset_progress(s);
    s->state = WPS_SCAN_ITERATE;
    s->stop_reason = WPS_SCAN_STOP_NONE;
    s->started_us = now_us;
    s->last_update_us = now_us;
    return AKN_OK;
}

akn_err_t wps_scan_ap_lockout(wps_scan_t *s, uint64_t now_us)
{
    if (s == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!is_active(s->state)) {
        return AKN_ERR_STATE;
    }
    if (now_us < s->last_update_us) {
        return AKN_ERR_INVALID_ARG;
    }
    update_elapsed(s, now_us);
    s->state = WPS_SCAN_LOCKED;
    s->stop_reason = WPS_SCAN_STOP_AP_LOCKED;
    return AKN_OK;
}

uint64_t wps_scan_elapsed_ms(const wps_scan_t *s)
{
    return s == NULL ? 0u : s->elapsed_us / 1000u;
}

const char *wps_scan_state_str(wps_scan_state_t state)
{
    switch (state) {
        case WPS_SCAN_IDLE:
            return "idle";
        case WPS_SCAN_ITERATE:
            return "iterate";
        case WPS_SCAN_BACKOFF:
            return "backoff";
        case WPS_SCAN_LOCKED:
            return "locked";
        case WPS_SCAN_DONE:
            return "done";
        case WPS_SCAN_STOPPED:
            return "stopped";
        case WPS_SCAN_ERROR:
            return "error";
    }
    return "?";
}

const char *wps_scan_stop_reason_str(wps_scan_stop_reason_t reason)
{
    switch (reason) {
        case WPS_SCAN_STOP_NONE:
            return "none";
        case WPS_SCAN_STOP_FOUND:
            return "found";
        case WPS_SCAN_STOP_EXHAUSTED:
            return "exhausted";
        case WPS_SCAN_STOP_USER:
            return "user";
        case WPS_SCAN_STOP_LOCKED:
            return "locked";
        case WPS_SCAN_STOP_AP_LOCKED:
            return "ap_locked";
        case WPS_SCAN_STOP_ERROR:
            return "error";
    }
    return "?";
}
