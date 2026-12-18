/*
 * wps_air_port_fake.c — test substitute for port/wps_air_port.c in the radio
 * emulator image (TASKS.md AKN-0034, ADR-0082). Same API without esp_wifi:
 * drives the production pure wps_pin scanner with scripted split outcomes and
 * walks one stage per step (auth, assoc, EAPOL, EAP identity, M1/M2, M3/M4,
 * M5/M6, M7/M8, M8 done), then completes an attempt from emu_wps_scene:
 *   0 split success   (AP PIN 00010009: first half 0001 then FOUND, fake SSID/PSK)
 *   1 split fail      (every candidate rejected -> backoff/lockout policy)
 *   2 single success  (matching PIN -> FOUND, else NACK)
 *   3 single NACK
 *   4 single AP locked (WPS Config Error 15 -> LOCKED, retry 30 s)
 *   5 single timeout
 *   6 error
 *   7 port unavailable (open fails)
 * Integration evidence only: no frame is on the air and no DH/AES exchange
 * happens; real on-air interoperability is HIL-38. Prints numeric/state
 * evidence lines only — never PIN/SSID/PSK/BSSID.
 */
#include "akn_wps_air_port.h"

#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "wps_pin.h"

#define STAGE_COUNT 9u

volatile uint8_t emu_wps_scene;

enum {
    SCENE_SPLIT_SUCCESS = 0,
    SCENE_SPLIT_FAIL = 1,
    SCENE_SINGLE_SUCCESS = 2,
    SCENE_SINGLE_NACK = 3,
    SCENE_SINGLE_LOCKED = 4,
    SCENE_SINGLE_TIMEOUT = 5,
    SCENE_ERROR = 6,
    SCENE_UNAVAILABLE = 7,
};

static const wps_air_state_t k_stages[STAGE_COUNT] = {
    WPS_AIR_STATE_AUTH,  WPS_AIR_STATE_ASSOC, WPS_AIR_STATE_EAPOL_START,
    WPS_AIR_STATE_IDENTITY, WPS_AIR_STATE_M1_SENT, WPS_AIR_STATE_M3_SENT,
    WPS_AIR_STATE_M5_SENT,  WPS_AIR_STATE_M7_SENT, WPS_AIR_STATE_DONE,
};

static const char k_ap_pin[9] = "00010009";
static const char k_ap_ssid[] = "LabAP";
static const char k_ap_psk[] = "LabPsk123456";
#define RETRY_AFTER_MS 30000u

static bool s_open;
static uint8_t s_bssid[WPS_MAC_LEN];
static uint8_t s_channel;
static unsigned s_opens;
static unsigned s_closes;

static akn_wps_air_port_state_t s_state;
static akn_wps_air_port_cfg_t s_cfg;
static bool s_single;
static char s_single_pin[WPS_PIN_LEN + 1u];
static uint32_t s_single_attempted;
static bool s_ap_locked;
static bool s_have_result;
static char s_res_pin[WPS_PIN_LEN + 1u];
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

static uint64_t now_us(void)
{
    return (uint64_t)esp_timer_get_time();
}

static void radio_down(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
}

static void print_close(void)
{
    printf("emu-wps: close opens=%u closes=%u\n", s_opens, s_closes);
}

static bool scene_is(uint8_t s)
{
    return emu_wps_scene == s;
}

akn_err_t akn_wps_air_port_open(const uint8_t bssid[WPS_MAC_LEN], uint8_t channel)
{
    if (bssid == NULL || channel < AKN_WPS_AIR_CHANNEL_MIN ||
        channel > AKN_WPS_AIR_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (scene_is(SCENE_UNAVAILABLE)) {
        printf("emu-wps: unavailable\n");
        return AKN_ERR_IO;
    }
    if (!s_open) {
        s_open = true;
        s_opens++;
        printf("emu-wps: open ch=%u\n", (unsigned)channel);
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
        wps_scan_stop(&s_scan, now_us());
    }
    s_state = AKN_WPS_AIR_PORT_STOPPED;
    memset(s_single_pin, 0, sizeof s_single_pin);
    printf("emu-wps: stop\n");
    radio_down();
    print_close();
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
    uint8_t before = s_open ? 1u : 0u;
    memset(s_single_pin, 0, sizeof s_single_pin);
    radio_down();
    if (before != 0u) {
        print_close();
    }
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
    s_started_us = now_us();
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
    err = wps_scan_start(&s_scan, &s_cfg.scan_cfg, now_us());
    if (err != AKN_OK) {
        return err;
    }
    s_state = AKN_WPS_AIR_PORT_RUNNING;
    printf("emu-wps: start mode=split ch=%u\n", (unsigned)s_channel);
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
    printf("emu-wps: start mode=single ch=%u\n", (unsigned)s_channel);
    return AKN_OK;
}

static wps_send_result_t fake_send(void *ctx, const char *pin, wps_scan_phase_t phase,
                                   uint32_t index)
{
    (void)ctx;
    (void)index;
    if (scene_is(SCENE_ERROR)) {
        return WPS_SEND_ERROR;
    }
    if (scene_is(SCENE_SINGLE_LOCKED)) {
        s_ap_locked = true;
        return WPS_SEND_FAILED;
    }
    if (scene_is(SCENE_SPLIT_FAIL) || scene_is(SCENE_SINGLE_NACK) ||
        scene_is(SCENE_SINGLE_TIMEOUT)) {
        return WPS_SEND_FAILED;
    }
    if (phase == WPS_SCAN_PHASE_FIRST) {
        if (strncmp(pin, k_ap_pin, WPS_PIN_FIRST_LEN) == 0) {
            return WPS_SEND_HALF_FOUND;
        }
        return WPS_SEND_FAILED;
    }
    return (strcmp(pin, k_ap_pin) == 0) ? WPS_SEND_FOUND : WPS_SEND_FAILED;
}

static void complete_split(void)
{
    uint64_t now = now_us();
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
    if (res == WPS_SEND_HALF_FOUND) {
        printf("emu-wps: half_found attempts=%lu\n", (unsigned long)s_scan.attempted);
    }
    if (s_ap_locked) {
        (void)wps_scan_ap_lockout(&s_scan, now);
    }
    if (s_scan.state == WPS_SCAN_DONE) {
        if (s_scan.stop_reason == WPS_SCAN_STOP_FOUND && s_scan.have_found_pin) {
            s_have_result = true;
            memcpy(s_res_pin, s_scan.found_pin, WPS_PIN_LEN);
            s_res_pin[WPS_PIN_LEN] = '\0';
            (void)snprintf(s_res_ssid, sizeof s_res_ssid, "%s", k_ap_ssid);
            (void)snprintf(s_res_psk, sizeof s_res_psk, "%s", k_ap_psk);
            s_res_auth = 0x0020u;
            s_res_encr = 0x0008u;
            s_state = AKN_WPS_AIR_PORT_FOUND;
            printf("emu-wps: found attempts=%lu\n", (unsigned long)s_scan.attempted);
        } else {
            s_state = AKN_WPS_AIR_PORT_EXHAUSTED;
        }
        radio_down();
        print_close();
    } else if (s_scan.state == WPS_SCAN_LOCKED) {
        if (s_scan.stop_reason == WPS_SCAN_STOP_AP_LOCKED) {
            s_ap_locked = true;
        }
        s_state = AKN_WPS_AIR_PORT_LOCKED;
        printf("emu-wps: locked ap=%u\n", s_ap_locked ? 1u : 0u);
        radio_down();
        print_close();
    } else if (s_scan.state == WPS_SCAN_ERROR) {
        s_state = AKN_WPS_AIR_PORT_ERROR;
        printf("emu-wps: error\n");
        radio_down();
        print_close();
    }
}

static void complete_single(void)
{
    s_single_attempted = 1u;
    if (scene_is(SCENE_SINGLE_LOCKED)) {
        s_last_outcome = WPS_AIR_OUTCOME_AP_LOCKED;
        s_last_reason = WPS_AIR_REASON_CONFIG_ERROR;
        s_ap_locked = true;
        s_stage = WPS_AIR_STATE_DONE;
        s_state = AKN_WPS_AIR_PORT_LOCKED;
        printf("emu-wps: locked ap=1 retry=%u\n", (unsigned)RETRY_AFTER_MS);
    } else if (scene_is(SCENE_SINGLE_TIMEOUT)) {
        s_last_outcome = WPS_AIR_OUTCOME_TIMEOUT;
        s_last_reason = WPS_AIR_REASON_TIMEOUT;
        s_stage = WPS_AIR_STATE_DONE;
        s_state = AKN_WPS_AIR_PORT_EXHAUSTED;
        printf("emu-wps: timeout attempts=1\n");
    } else if (scene_is(SCENE_ERROR)) {
        s_last_outcome = WPS_AIR_OUTCOME_ERROR;
        s_last_reason = WPS_AIR_REASON_TX;
        s_stage = WPS_AIR_STATE_FAILED;
        s_state = AKN_WPS_AIR_PORT_ERROR;
        printf("emu-wps: error\n");
    } else if (!scene_is(SCENE_SINGLE_NACK) && strcmp(s_single_pin, k_ap_pin) == 0) {
        s_last_outcome = WPS_AIR_OUTCOME_SUCCESS;
        s_last_reason = WPS_AIR_REASON_NONE;
        s_stage = WPS_AIR_STATE_DONE;
        s_have_result = true;
        memcpy(s_res_pin, s_single_pin, WPS_PIN_LEN);
        s_res_pin[WPS_PIN_LEN] = '\0';
        (void)snprintf(s_res_ssid, sizeof s_res_ssid, "%s", k_ap_ssid);
        (void)snprintf(s_res_psk, sizeof s_res_psk, "%s", k_ap_psk);
        s_res_auth = 0x0020u;
        s_res_encr = 0x0008u;
        s_state = AKN_WPS_AIR_PORT_FOUND;
        printf("emu-wps: found attempts=1\n");
    } else {
        s_last_outcome = WPS_AIR_OUTCOME_PIN_FAILED;
        s_last_reason = WPS_AIR_REASON_NACK;
        s_stage = WPS_AIR_STATE_DONE;
        s_state = AKN_WPS_AIR_PORT_EXHAUSTED;
        printf("emu-wps: nack attempts=1\n");
    }
    memset(s_single_pin, 0, sizeof s_single_pin);
    radio_down();
    print_close();
}

bool akn_wps_air_port_step(void)
{
    if (s_state != AKN_WPS_AIR_PORT_RUNNING) {
        return false;
    }
    if (!s_single && s_scan.state == WPS_SCAN_BACKOFF) {
        uint64_t now = now_us();
        if (now < s_scan.backoff_until_us) {
            (void)wps_scan_tick(&s_scan, now, fake_send, NULL);
            return true;
        }
    }
    if (s_stage_idx < STAGE_COUNT) {
        s_stage = k_stages[s_stage_idx];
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
    uint64_t now = now_us();
    out->elapsed_ms = (now >= s_started_us) ? (now - s_started_us) / 1000u : 0u;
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
        uint64_t rem = (s_scan.backoff_until_us > now)
                           ? (s_scan.backoff_until_us - now) / 1000u
                           : 0u;
        out->retry_after_ms = (uint32_t)rem;
    } else if (s_state == AKN_WPS_AIR_PORT_LOCKED) {
        out->retry_after_ms = RETRY_AFTER_MS;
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
