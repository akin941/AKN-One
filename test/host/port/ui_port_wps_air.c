/*
 * ui_port_wps_air.c — host UI test port: fake akn_wps_air_port + wps_tick
 * (ui_port_wps_air.h, TASKS.md AKN-0034). Uses the real pure wps_pin scanner
 * so split progress/backoff/lockout are the production policy; stage walk and
 * single-PIN outcomes are scripted. Test-only; nothing is on the air.
 */
#include "ui_port_wps_air.h"

#include <stdio.h>
#include <string.h>

#include "akn_hal.h"
#include "akn_wps_air_port.h"
#include "wps_pin.h"
#include "wps_tick.h"

#define STAGE_MAX 9u

static const wps_air_state_t k_stages[STAGE_MAX] = {
    WPS_AIR_STATE_AUTH,  WPS_AIR_STATE_ASSOC, WPS_AIR_STATE_EAPOL_START,
    WPS_AIR_STATE_IDENTITY, WPS_AIR_STATE_M1_SENT, WPS_AIR_STATE_M3_SENT,
    WPS_AIR_STATE_M5_SENT,  WPS_AIR_STATE_M7_SENT, WPS_AIR_STATE_DONE,
};

static ui_wps_scene_t s_scene;
static char s_ap_pin[9] = "00010009";
static char s_ap_ssid[33] = "LabAP";
static char s_ap_psk[65] = "LabPsk123456";
static uint32_t s_retry_ms = 30000u;
static unsigned s_stage_steps = STAGE_MAX;
static bool s_tick_running;

static bool s_open;
static uint8_t s_bssid[6];
static uint8_t s_channel;
static unsigned s_opens;
static unsigned s_closes;

static akn_wps_air_port_state_t s_state;
static akn_wps_air_port_cfg_t s_cfg;
static bool s_single;
static char s_single_pin[9];
static uint32_t s_single_attempted;
static bool s_ap_locked;
static bool s_have_result;
static char s_res_pin[9];
static char s_res_ssid[33];
static char s_res_psk[65];
static uint16_t s_res_auth;
static uint16_t s_res_encr;
static wps_scan_t s_scan;
static wps_air_state_t s_stage;
static wps_air_outcome_t s_last_outcome;
static wps_air_fail_reason_t s_last_reason;
static uint32_t s_stage_idx;
static uint64_t s_started_us;

void ui_port_wps_air_reset(void)
{
    s_scene = UI_WPS_SCENE_SPLIT_SUCCESS;
    (void)snprintf(s_ap_pin, sizeof s_ap_pin, "%s", "00010009");
    (void)snprintf(s_ap_ssid, sizeof s_ap_ssid, "%s", "LabAP");
    (void)snprintf(s_ap_psk, sizeof s_ap_psk, "%s", "LabPsk123456");
    s_retry_ms = 30000u;
    s_stage_steps = STAGE_MAX;
    s_tick_running = false;
    s_open = false;
    memset(s_bssid, 0, sizeof s_bssid);
    s_channel = 0u;
    s_opens = 0u;
    s_closes = 0u;
    s_state = AKN_WPS_AIR_PORT_IDLE;
    memset(&s_cfg, 0, sizeof s_cfg);
    s_single = false;
    memset(s_single_pin, 0, sizeof s_single_pin);
    s_single_attempted = 0u;
    s_ap_locked = false;
    s_have_result = false;
    memset(s_res_pin, 0, sizeof s_res_pin);
    memset(s_res_ssid, 0, sizeof s_res_ssid);
    memset(s_res_psk, 0, sizeof s_res_psk);
    s_res_auth = 0u;
    s_res_encr = 0u;
    wps_scan_init(&s_scan);
    s_stage = WPS_AIR_STATE_IDLE;
    s_last_outcome = WPS_AIR_OUTCOME_NONE;
    s_last_reason = WPS_AIR_REASON_NONE;
    s_stage_idx = 0u;
    s_started_us = 0u;
}

void ui_port_wps_air_set_scene(ui_wps_scene_t scene)
{
    s_scene = scene;
}

void ui_port_wps_air_set_ap(const char *pin, const char *ssid, const char *psk)
{
    if (pin != NULL) {
        (void)snprintf(s_ap_pin, sizeof s_ap_pin, "%s", pin);
    }
    if (ssid != NULL) {
        (void)snprintf(s_ap_ssid, sizeof s_ap_ssid, "%s", ssid);
    }
    if (psk != NULL) {
        (void)snprintf(s_ap_psk, sizeof s_ap_psk, "%s", psk);
    }
}

void ui_port_wps_air_set_retry_ms(uint32_t ms)
{
    s_retry_ms = ms;
}

void ui_port_wps_air_set_stages(unsigned stages)
{
    if (stages < 1u) {
        stages = 1u;
    }
    if (stages > STAGE_MAX) {
        stages = STAGE_MAX;
    }
    s_stage_steps = stages;
}

unsigned ui_port_wps_air_opens(void)
{
    return s_opens;
}

unsigned ui_port_wps_air_closes(void)
{
    return s_closes;
}

bool ui_port_wps_air_is_open(void)
{
    return s_open;
}

bool ui_port_wps_air_tick_running(void)
{
    return s_tick_running;
}

const uint8_t *ui_port_wps_air_last_bssid(void)
{
    return s_bssid;
}

uint8_t ui_port_wps_air_last_channel(void)
{
    return s_channel;
}

uint32_t ui_port_wps_air_last_pin_attempts(void)
{
    return s_single ? s_single_attempted : s_scan.attempted;
}

bool ui_port_wps_air_single_started(void)
{
    return s_single;
}

static void radio_down(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
}

static wps_send_result_t fake_send(void *ctx, const char *pin, wps_scan_phase_t phase,
                                   uint32_t index)
{
    (void)ctx;
    (void)index;
    if (s_scene == UI_WPS_SCENE_ERROR) {
        return WPS_SEND_ERROR;
    }
    if (s_scene == UI_WPS_SCENE_SINGLE_LOCKED) {
        s_ap_locked = true;
        return WPS_SEND_FAILED;
    }
    if (s_scene == UI_WPS_SCENE_SPLIT_FAIL || s_scene == UI_WPS_SCENE_SINGLE_NACK ||
        s_scene == UI_WPS_SCENE_SINGLE_TIMEOUT) {
        return WPS_SEND_FAILED;
    }
    if (phase == WPS_SCAN_PHASE_FIRST) {
        if (strncmp(pin, s_ap_pin, WPS_PIN_FIRST_LEN) == 0) {
            return WPS_SEND_HALF_FOUND;
        }
        return WPS_SEND_FAILED;
    }
    if (strcmp(pin, s_ap_pin) == 0) {
        return WPS_SEND_FOUND;
    }
    return WPS_SEND_FAILED;
}

akn_err_t akn_wps_air_port_open(const uint8_t bssid[WPS_MAC_LEN], uint8_t channel)
{
    if (bssid == NULL || channel < AKN_WPS_AIR_CHANNEL_MIN ||
        channel > AKN_WPS_AIR_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_scene == UI_WPS_SCENE_UNAVAILABLE) {
        return AKN_ERR_IO;
    }
    if (!s_open) {
        s_open = true;
        s_opens++;
    }
    memcpy(s_bssid, bssid, WPS_MAC_LEN);
    s_channel = channel;
    return AKN_OK;
}

static void finish_stop(void)
{
    if (s_single) {
        s_stage = WPS_AIR_STATE_STOPPED;
    } else {
        wps_scan_stop(&s_scan, (uint64_t)akn_hal_now_us());
    }
    s_state = AKN_WPS_AIR_PORT_STOPPED;
    memset(s_single_pin, 0, sizeof s_single_pin);
    radio_down();
}

void akn_wps_air_port_stop(void)
{
    if (s_state != AKN_WPS_AIR_PORT_RUNNING) {
        return;
    }
    finish_stop();
}

void akn_wps_air_port_close(void)
{
    if (s_state == AKN_WPS_AIR_PORT_RUNNING) {
        finish_stop();
        return;
    }
    memset(s_single_pin, 0, sizeof s_single_pin);
    radio_down();
}

static akn_err_t start_common(const akn_wps_air_port_cfg_t *cfg)
{
    if (cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (s_state == AKN_WPS_AIR_PORT_RUNNING) {
        return AKN_ERR_STATE;
    }
    if (cfg->ssid_len > sizeof cfg->ssid) {
        return AKN_ERR_INVALID_ARG;
    }
    wps_scan_cfg_t sc = cfg->scan_cfg;
    if (sc.max_failures == 0u && sc.max_lockouts == 0u && sc.backoff_base_ms == 0u) {
        wps_scan_cfg_default(&sc);
    }
    if (wps_scan_cfg_validate(&sc) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    s_cfg = *cfg;
    s_cfg.scan_cfg = sc;
    s_ap_locked = false;
    s_have_result = false;
    memset(s_res_pin, 0, sizeof s_res_pin);
    memset(s_res_ssid, 0, sizeof s_res_ssid);
    memset(s_res_psk, 0, sizeof s_res_psk);
    s_res_auth = 0u;
    s_res_encr = 0u;
    s_stage = WPS_AIR_STATE_IDLE;
    s_last_outcome = WPS_AIR_OUTCOME_NONE;
    s_last_reason = WPS_AIR_REASON_NONE;
    s_stage_idx = 0u;
    s_started_us = (uint64_t)akn_hal_now_us();
    return AKN_OK;
}

akn_err_t akn_wps_air_port_start(const akn_wps_air_port_cfg_t *cfg)
{
    akn_err_t err = start_common(cfg);
    if (err != AKN_OK) {
        return err;
    }
    s_single = false;
    s_single_attempted = 0u;
    wps_scan_init(&s_scan);
    err = wps_scan_start(&s_scan, &s_cfg.scan_cfg, (uint64_t)akn_hal_now_us());
    if (err != AKN_OK) {
        return err;
    }
    s_state = AKN_WPS_AIR_PORT_RUNNING;
    return AKN_OK;
}

akn_err_t akn_wps_air_port_start_single(const akn_wps_air_port_cfg_t *cfg, const char *pin)
{
    if (pin == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    bool trivial = false;
    if (wps_pin_validate(pin, WPS_PIN_LEN, &trivial) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    (void)trivial;
    akn_err_t err = start_common(cfg);
    if (err != AKN_OK) {
        return err;
    }
    s_single = true;
    memcpy(s_single_pin, pin, WPS_PIN_LEN);
    s_single_pin[WPS_PIN_LEN] = '\0';
    s_single_attempted = 0u;
    wps_scan_init(&s_scan);
    s_state = AKN_WPS_AIR_PORT_RUNNING;
    return AKN_OK;
}

static void complete_split(void)
{
    uint64_t now = (uint64_t)akn_hal_now_us();
    wps_scan_phase_t phase = s_scan.phase;
    uint32_t index = s_scan.index;
    char pin[WPS_PIN_LEN + 1u];
    if (phase == WPS_SCAN_PHASE_FIRST) {
        (void)wps_pin_candidate_first(index, pin);
    } else {
        (void)wps_pin_candidate_second(s_scan.first_half, index, pin);
    }
    wps_send_result_t res = fake_send(NULL, pin, phase, index);
    if (res == WPS_SEND_HALF_FOUND) {
        s_last_outcome = WPS_AIR_OUTCOME_HALF_FOUND;
        s_last_reason = WPS_AIR_REASON_NONE;
    } else if (res == WPS_SEND_FOUND) {
        s_last_outcome = WPS_AIR_OUTCOME_SUCCESS;
        s_last_reason = WPS_AIR_REASON_NONE;
    } else if (res == WPS_SEND_ERROR) {
        s_last_outcome = WPS_AIR_OUTCOME_ERROR;
        s_last_reason = WPS_AIR_REASON_TX;
    } else {
        s_last_outcome = s_ap_locked ? WPS_AIR_OUTCOME_AP_LOCKED : WPS_AIR_OUTCOME_PIN_FAILED;
        s_last_reason = s_ap_locked ? WPS_AIR_REASON_CONFIG_ERROR : WPS_AIR_REASON_NACK;
    }
    (void)wps_scan_tick(&s_scan, now, fake_send, NULL);
    if (s_ap_locked) {
        (void)wps_scan_ap_lockout(&s_scan, now);
    }
    if (s_scan.state == WPS_SCAN_DONE) {
        if (s_scan.stop_reason == WPS_SCAN_STOP_FOUND && s_scan.have_found_pin) {
            s_have_result = true;
            memcpy(s_res_pin, s_scan.found_pin, WPS_PIN_LEN);
            s_res_pin[WPS_PIN_LEN] = '\0';
            (void)snprintf(s_res_ssid, sizeof s_res_ssid, "%s", s_ap_ssid);
            (void)snprintf(s_res_psk, sizeof s_res_psk, "%s", s_ap_psk);
            s_res_auth = 0x0020u;
            s_res_encr = 0x0008u;
            s_state = AKN_WPS_AIR_PORT_FOUND;
        } else {
            s_state = AKN_WPS_AIR_PORT_EXHAUSTED;
        }
        radio_down();
    } else if (s_scan.state == WPS_SCAN_LOCKED) {
        if (s_scan.stop_reason == WPS_SCAN_STOP_AP_LOCKED) {
            s_ap_locked = true;
        }
        s_state = AKN_WPS_AIR_PORT_LOCKED;
        radio_down();
    } else if (s_scan.state == WPS_SCAN_ERROR) {
        s_state = AKN_WPS_AIR_PORT_ERROR;
        radio_down();
    }
}

static void complete_single(void)
{
    s_single_attempted = 1u;
    if (s_scene == UI_WPS_SCENE_SINGLE_LOCKED) {
        s_last_outcome = WPS_AIR_OUTCOME_AP_LOCKED;
        s_last_reason = WPS_AIR_REASON_CONFIG_ERROR;
        s_ap_locked = true;
        s_stage = WPS_AIR_STATE_DONE;
        s_state = AKN_WPS_AIR_PORT_LOCKED;
        memset(s_single_pin, 0, sizeof s_single_pin);
        radio_down();
        return;
    }
    if (s_scene == UI_WPS_SCENE_SINGLE_TIMEOUT) {
        s_last_outcome = WPS_AIR_OUTCOME_TIMEOUT;
        s_last_reason = WPS_AIR_REASON_TIMEOUT;
        s_stage = WPS_AIR_STATE_DONE;
        s_state = AKN_WPS_AIR_PORT_EXHAUSTED;
        memset(s_single_pin, 0, sizeof s_single_pin);
        radio_down();
        return;
    }
    if (s_scene == UI_WPS_SCENE_ERROR) {
        s_last_outcome = WPS_AIR_OUTCOME_ERROR;
        s_last_reason = WPS_AIR_REASON_TX;
        s_stage = WPS_AIR_STATE_FAILED;
        s_state = AKN_WPS_AIR_PORT_ERROR;
        memset(s_single_pin, 0, sizeof s_single_pin);
        radio_down();
        return;
    }
    if (s_scene != UI_WPS_SCENE_SINGLE_NACK && strcmp(s_single_pin, s_ap_pin) == 0) {
        s_last_outcome = WPS_AIR_OUTCOME_SUCCESS;
        s_last_reason = WPS_AIR_REASON_NONE;
        s_stage = WPS_AIR_STATE_DONE;
        s_have_result = true;
        memcpy(s_res_pin, s_single_pin, WPS_PIN_LEN);
        s_res_pin[WPS_PIN_LEN] = '\0';
        (void)snprintf(s_res_ssid, sizeof s_res_ssid, "%s", s_ap_ssid);
        (void)snprintf(s_res_psk, sizeof s_res_psk, "%s", s_ap_psk);
        s_res_auth = 0x0020u;
        s_res_encr = 0x0008u;
        s_state = AKN_WPS_AIR_PORT_FOUND;
    } else {
        s_last_outcome = WPS_AIR_OUTCOME_PIN_FAILED;
        s_last_reason = WPS_AIR_REASON_NACK;
        s_stage = WPS_AIR_STATE_DONE;
        s_state = AKN_WPS_AIR_PORT_EXHAUSTED;
    }
    memset(s_single_pin, 0, sizeof s_single_pin);
    radio_down();
}

bool akn_wps_air_port_step(void)
{
    if (s_state != AKN_WPS_AIR_PORT_RUNNING) {
        return false;
    }
    if (!s_single && s_scan.state == WPS_SCAN_BACKOFF) {
        uint64_t now = (uint64_t)akn_hal_now_us();
        if (now < s_scan.backoff_until_us) {
            (void)wps_scan_tick(&s_scan, now, fake_send, NULL);
            return true;
        }
    }
    if (s_stage_idx < s_stage_steps) {
        size_t denom = s_stage_steps > 1u ? (size_t)s_stage_steps - 1u : 1u;
        size_t si = (size_t)s_stage_idx * (STAGE_MAX - 1u) / denom;
        if (si >= STAGE_MAX) {
            si = STAGE_MAX - 1u;
        }
        s_stage = k_stages[si];
        s_stage_idx++;
        return true;
    }
    s_stage_idx = 0u;
    if (s_single) {
        complete_single();
        return s_state == AKN_WPS_AIR_PORT_RUNNING;
    }
    complete_split();
    return s_state == AKN_WPS_AIR_PORT_RUNNING;
}

void akn_wps_air_port_status(akn_wps_air_port_status_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->state = s_state;
    out->scan_state = s_scan.state;
    out->phase = s_scan.phase;
    out->stop_reason = s_scan.stop_reason;
    out->ap_locked = s_ap_locked;
    out->radio_open = s_open;
    out->attempted = s_single ? s_single_attempted : s_scan.attempted;
    out->sent = s_single ? s_single_attempted : s_scan.sent;
    out->elapsed_ms = ((uint64_t)akn_hal_now_us() >= s_started_us)
                          ? ((uint64_t)akn_hal_now_us() - s_started_us) / 1000u
                          : 0u;
    out->stage = s_stage;
    out->last_outcome = s_last_outcome;
    out->last_reason = s_last_reason;
    if (!s_single) {
        out->candidate_index = s_scan.index;
        out->first_half = s_scan.first_half;
        out->consecutive_failures = s_scan.consecutive_failures;
        out->lockout_count = s_scan.lockout_count;
    }
    if (s_state == AKN_WPS_AIR_PORT_RUNNING && !s_single &&
        s_scan.state == WPS_SCAN_BACKOFF) {
        uint64_t now = (uint64_t)akn_hal_now_us();
        uint64_t rem = (s_scan.backoff_until_us > now)
                           ? (s_scan.backoff_until_us - now) / 1000u
                           : 0u;
        out->retry_after_ms = (uint32_t)rem;
    } else if (s_state == AKN_WPS_AIR_PORT_LOCKED) {
        out->retry_after_ms = s_retry_ms;
    }
    out->have_result = s_have_result && s_state == AKN_WPS_AIR_PORT_FOUND;
    if (out->have_result) {
        memcpy(out->pin, s_res_pin, sizeof out->pin);
        memcpy(out->ssid, s_res_ssid, sizeof out->ssid);
        memcpy(out->psk, s_res_psk, sizeof out->psk);
        out->auth_type = s_res_auth;
        out->encr_type = s_res_encr;
    }
}

/* ---- wps_tick stubs ---------------------------------------------------------------------- */

akn_err_t wps_tick_start(void)
{
    s_tick_running = true;
    return AKN_OK;
}

void wps_tick_stop(void)
{
    s_tick_running = false;
}
