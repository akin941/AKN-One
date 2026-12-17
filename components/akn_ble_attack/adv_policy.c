/*
 * adv_policy.c — pure BLE advertising policy limits and single-radio arbiter
 * (TASKS.md AKN-0010 AC 3/AC 4, ADR-0053). No ESP-IDF headers, no clock:
 * callers pass timestamps in milliseconds, so every boundary is host-testable.
 */
#include "akn_ble_attack.h"

#include <string.h>

akn_err_t ble_adv_policy_apply(const ble_adv_request_t *req, ble_adv_effective_t *out)
{
    if (req == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (req->interval_ms == 0u || req->duration_ms == 0u || req->burst == 0u) {
        return AKN_ERR_INVALID_ARG;
    }

    uint16_t interval = req->interval_ms;
    if (interval < AKN_BLE_ADV_MIN_INTERVAL_MS) {
        interval = AKN_BLE_ADV_MIN_INTERVAL_MS;
    } else if (interval > AKN_BLE_ADV_MAX_INTERVAL_MS) {
        interval = AKN_BLE_ADV_MAX_INTERVAL_MS;
    }

    uint32_t duration = req->duration_ms;
    if (duration > AKN_BLE_ADV_MAX_DURATION_MS) {
        duration = AKN_BLE_ADV_MAX_DURATION_MS;
    }

    uint8_t burst = req->burst;
    if (burst > AKN_BLE_ADV_MAX_BURST) {
        burst = AKN_BLE_ADV_MAX_BURST;
    }

    /* 0.625 ms units, rounded up so the clamped interval is never shortened. */
    uint32_t units = ((uint32_t)interval * 8u + 4u) / 5u;
    if (units < AKN_BLE_ADV_ITVL_UNITS_MIN) {
        units = AKN_BLE_ADV_ITVL_UNITS_MIN;
    } else if (units > AKN_BLE_ADV_ITVL_UNITS_MAX) {
        units = AKN_BLE_ADV_ITVL_UNITS_MAX;
    }

    out->interval_ms = interval;
    out->itvl_units = (uint16_t)units;
    out->duration_ms = duration;
    out->burst = burst;
    return AKN_OK;
}

void ble_radio_arbiter_init(ble_radio_arbiter_t *a)
{
    if (a != NULL) {
        memset(a, 0, sizeof(*a));
        a->mode = BLE_RADIO_IDLE;
    }
}

akn_err_t ble_radio_scan_begin(ble_radio_arbiter_t *a)
{
    if (a == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (a->mode != BLE_RADIO_IDLE && a->mode != BLE_RADIO_SCAN) {
        return AKN_ERR_BUSY; /* one radio: advertising or a connection owns it */
    }
    a->mode = BLE_RADIO_SCAN;
    return AKN_OK;
}

void ble_radio_scan_end(ble_radio_arbiter_t *a)
{
    if (a != NULL && a->mode == BLE_RADIO_SCAN) {
        a->mode = BLE_RADIO_IDLE;
    }
}

akn_err_t ble_radio_connect_begin(ble_radio_arbiter_t *a)
{
    if (a == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (a->mode != BLE_RADIO_IDLE) {
        return AKN_ERR_BUSY;
    }
    a->mode = BLE_RADIO_CONNECT;
    return AKN_OK;
}

void ble_radio_connect_end(ble_radio_arbiter_t *a)
{
    if (a != NULL && a->mode == BLE_RADIO_CONNECT) {
        a->mode = BLE_RADIO_IDLE;
    }
}

akn_err_t ble_radio_adv_begin(ble_radio_arbiter_t *a, const ble_adv_request_t *req,
                              uint32_t now_ms, ble_adv_effective_t *out_eff)
{
    if (a == NULL || req == NULL || out_eff == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    ble_adv_effective_t eff;
    AKN_CHECK_RET(ble_adv_policy_apply(req, &eff));

    if (a->mode != BLE_RADIO_IDLE) {
        return AKN_ERR_BUSY; /* scan, advertising or a connection owns the radio */
    }
    if (a->adv_started_once &&
        (uint32_t)(now_ms - a->adv_last_stop_ms) < AKN_BLE_ADV_MIN_RESTART_GAP_MS) {
        return AKN_ERR_BUSY; /* restart cool-down */
    }
    if (!a->rate_window_valid) {
        a->rate_window_valid = true;
        a->rate_window_start_ms = now_ms;
        a->rate_starts = 0u;
    } else if ((uint32_t)(now_ms - a->rate_window_start_ms) >= AKN_BLE_ADV_START_WINDOW_MS) {
        a->rate_window_start_ms = now_ms;
        a->rate_starts = 0u;
    }
    if (a->rate_starts >= AKN_BLE_ADV_MAX_STARTS) {
        return AKN_ERR_BUSY; /* start rate limit reached */
    }

    a->mode = BLE_RADIO_ADV;
    a->adv_start_ms = now_ms;
    a->adv_duration_ms = eff.duration_ms;
    a->adv_burst_used = 1u;
    a->adv_burst_max = eff.burst;
    a->rate_starts++;
    *out_eff = eff;
    return AKN_OK;
}

akn_err_t ble_radio_adv_stop(ble_radio_arbiter_t *a, uint32_t now_ms)
{
    if (a == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (a->mode != BLE_RADIO_ADV) {
        return AKN_ERR_STATE;
    }
    a->mode = BLE_RADIO_IDLE;
    a->adv_started_once = true;
    a->adv_last_stop_ms = now_ms;
    return AKN_OK;
}

bool ble_radio_adv_expired(const ble_radio_arbiter_t *a, uint32_t now_ms)
{
    if (a == NULL || a->mode != BLE_RADIO_ADV) {
        return false;
    }
    return (uint32_t)(now_ms - a->adv_start_ms) >= a->adv_duration_ms;
}

akn_err_t ble_radio_adv_renew_payload(ble_radio_arbiter_t *a)
{
    if (a == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (a->mode != BLE_RADIO_ADV) {
        return AKN_ERR_STATE;
    }
    if (a->adv_burst_used >= a->adv_burst_max) {
        return AKN_ERR_BUSY;
    }
    a->adv_burst_used++;
    return AKN_OK;
}

ble_radio_mode_t ble_radio_mode(const ble_radio_arbiter_t *a)
{
    return (a == NULL) ? BLE_RADIO_IDLE : a->mode;
}
