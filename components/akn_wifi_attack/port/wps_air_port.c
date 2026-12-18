/*
 * wps_air_port.c — ESP-IDF port for the pure WPS on-air engine (AKN-0028,
 * ADR-0081). Target-only: the only esp_wifi caller for WPS. Opens an
 * unassociated WIFI_MODE_STA interface (RAM storage, never connects, writes
 * no station config), promiscuous MGMT+DATA RX on one channel, raw 802.11 TX
 * via esp_wifi_80211_tx with >= 100 ms spacing, and drives the pure
 * wps_air_core attempt state machine under the AKN-0027 wps_pin scanner
 * (3 failures / 30 s x lockout / max 3 lockouts; AP lockout latch). Stop and
 * close always leave the radio stopped and deinitialised. No PIN, SSID, PSK
 * or key material is logged.
 */
#include "akn_wps_air_port.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_mac.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"

#define WPS_AIR_RX_QUEUE_LEN 4u
#define WPS_AIR_TX_MIN_SPACING_US 100000u
#define WPS_AIR_POLL_DELAY_MS 10u

typedef struct {
    uint16_t len;
    uint8_t data[WPS_AIR_MAX_FRAME];
} wps_air_rx_frame_t;

static bool s_open;
static uint8_t s_channel;
static uint8_t s_bssid[WPS_MAC_LEN];
static uint8_t s_sta_mac[WPS_MAC_LEN];
static bool s_have_mac;
static uint64_t s_last_tx_us;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;

static QueueHandle_t s_rx_queue;
/* The WPS engine state (~2.7 KB) and the RX staging frame (~1 KB) are zero-initialised and
 * used only from task context, never DMA or IRAM; keeping them in internal .bss pushed the
 * fwupdate image's check minimum below the 200 000 B internal floor (AKN-0035, ADR-0083). */
static EXT_RAM_BSS_ATTR wps_air_rx_frame_t s_rx_stage;

static akn_wps_air_port_cfg_t s_cfg;
static wps_scan_t s_scan;
static EXT_RAM_BSS_ATTR wps_air_t s_air;
static akn_wps_air_port_state_t s_state;
static uint8_t s_uuid[WPS_UUID_LEN];
static uint32_t s_rx_frames;
static uint32_t s_rx_bad;
static bool s_stop_requested;
static volatile bool s_in_step;
static bool s_ap_lockout_pending;
static bool s_ap_locked;
static bool s_have_result;
static char s_res_pin[WPS_PIN_LEN + 1u];
static char s_res_ssid[33];
static char s_res_psk[65];
static uint16_t s_res_auth;
static uint16_t s_res_encr;
static bool s_single_mode;
static char s_single_pin[WPS_PIN_LEN + 1u];
static bool s_single_attempted;
static uint64_t s_single_started_us;
static wps_air_state_t s_stage;
static wps_air_outcome_t s_last_outcome;
static wps_air_fail_reason_t s_last_reason;

static void promisc_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    if (buf == NULL || s_rx_queue == NULL) {
        return;
    }
    if (type != WIFI_PKT_MGMT && type != WIFI_PKT_DATA) {
        return;
    }
    const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
    uint32_t n = (uint32_t)pkt->rx_ctrl.sig_len;
    if (n == 0u) {
        return;
    }
    size_t copy = n;
    if (copy > WPS_AIR_MAX_FRAME) {
        copy = WPS_AIR_MAX_FRAME;
    }
    s_rx_stage.len = (uint16_t)copy;
    memcpy(s_rx_stage.data, pkt->payload, copy);
    (void)xQueueSend(s_rx_queue, &s_rx_stage, 0);
}

static akn_err_t rx_queue_ensure(void)
{
    if (s_rx_queue != NULL) {
        return AKN_OK;
    }
    s_rx_queue = xQueueCreateWithCaps((UBaseType_t)WPS_AIR_RX_QUEUE_LEN,
                                      (UBaseType_t)sizeof(wps_air_rx_frame_t),
                                      (UBaseType_t)(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_rx_queue == NULL) {
        s_rx_queue = xQueueCreate((UBaseType_t)WPS_AIR_RX_QUEUE_LEN,
                                  (UBaseType_t)sizeof(wps_air_rx_frame_t));
    }
    return (s_rx_queue != NULL) ? AKN_OK : AKN_ERR_NO_MEM;
}

static bool rx_pop(uint8_t *buf, size_t *len)
{
    if (buf == NULL || len == NULL || !s_open || s_rx_queue == NULL) {
        return false;
    }
    wps_air_rx_frame_t f;
    if (xQueueReceive(s_rx_queue, &f, 0) != pdTRUE) {
        return false;
    }
    memcpy(buf, f.data, f.len);
    *len = f.len;
    return true;
}

static void radio_down(void)
{
    if (!s_open) {
        return;
    }
    (void)esp_wifi_set_promiscuous(false);
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
    if (s_rx_queue != NULL) {
        xQueueReset(s_rx_queue);
    }
    s_open = false;
    s_channel = 0u;
    s_last_tx_us = 0u;
}

akn_err_t akn_wps_air_port_open(const uint8_t bssid[WPS_MAC_LEN], uint8_t channel)
{
    if (bssid == NULL || channel < AKN_WPS_AIR_CHANNEL_MIN ||
        channel > AKN_WPS_AIR_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        memcpy(s_bssid, bssid, WPS_MAC_LEN);
        esp_err_t e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
        if (e != ESP_OK) {
            return AKN_ERR_IO;
        }
        s_channel = channel;
        return AKN_OK;
    }

    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return AKN_ERR_IO;
    }
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    e = esp_wifi_init(&cfg);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    /* Unassociated station interface required by esp_wifi_80211_tx (ADR-0069).
     * No esp_wifi_connect(), no station config written. */
    e = esp_wifi_set_mode(WIFI_MODE_STA);
    if (e != ESP_OK) {
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }
    e = esp_wifi_start();
    if (e != ESP_OK) {
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }
    (void)esp_wifi_set_promiscuous(false);
    akn_err_t qerr = rx_queue_ensure();
    if (qerr != AKN_OK) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        return qerr;
    }
    xQueueReset(s_rx_queue);
    const wifi_promiscuous_filter_t filter = {
        .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA,
    };
    (void)esp_wifi_set_promiscuous_filter(&filter);
    (void)esp_wifi_set_promiscuous_rx_cb(promisc_cb);
    e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    if (e != ESP_OK) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }
    if (!s_have_mac) {
        if (esp_read_mac(s_sta_mac, ESP_MAC_WIFI_STA) != ESP_OK) {
            (void)esp_wifi_stop();
            (void)esp_wifi_deinit();
            return AKN_ERR_IO;
        }
        s_have_mac = true;
    }
    e = esp_wifi_set_promiscuous(true);
    if (e != ESP_OK) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }
    memcpy(s_bssid, bssid, WPS_MAC_LEN);
    s_open = true;
    s_channel = channel;
    s_last_tx_us = 0u;
    s_tx_ok = 0u;
    s_tx_err = 0u;
    return AKN_OK;
}

static void wipe_single_pin(void)
{
    memset(s_single_pin, 0, sizeof s_single_pin);
}

static void finish_stop(void)
{
    uint64_t now = (uint64_t)esp_timer_get_time();
    if (s_single_mode) {
        s_stage = WPS_AIR_STATE_STOPPED;
    } else {
        wps_scan_stop(&s_scan, now);
    }
    s_state = AKN_WPS_AIR_PORT_STOPPED;
    s_stop_requested = false;
    wipe_single_pin();
    radio_down();
}

void akn_wps_air_port_stop(void)
{
    if (s_state != AKN_WPS_AIR_PORT_RUNNING) {
        return;
    }
    s_stop_requested = true;
    if (!s_in_step) {
        finish_stop();
    }
}

void akn_wps_air_port_close(void)
{
    if (s_state == AKN_WPS_AIR_PORT_RUNNING) {
        s_stop_requested = true;
    }
    if (!s_in_step) {
        if (s_state == AKN_WPS_AIR_PORT_RUNNING) {
            finish_stop();
        }
        s_stop_requested = false;
        wipe_single_pin();
        radio_down();
    }
}

static bool port_rng(void *ctx, uint8_t *out, size_t len)
{
    (void)ctx;
    if (out == NULL || len == 0u) {
        return false;
    }
    esp_fill_random(out, len);
    return true;
}

static akn_err_t port_tx(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > WPS_AIR_MAX_FRAME) {
        return AKN_ERR_INVALID_ARG;
    }
    /* At least 100 ms between raw TX frames; stop-aware. */
    for (;;) {
        if (s_stop_requested) {
            return AKN_ERR_STATE;
        }
        uint64_t now = (uint64_t)esp_timer_get_time();
        if (s_last_tx_us == 0u || now >= s_last_tx_us + WPS_AIR_TX_MIN_SPACING_US) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
    esp_err_t e = esp_wifi_80211_tx(WIFI_IF_STA, frame, (int)len, true);
    if (e != ESP_OK) {
        s_tx_err++;
        return AKN_ERR_IO;
    }
    s_tx_ok++;
    s_last_tx_us = (uint64_t)esp_timer_get_time();
    return AKN_OK;
}

static wps_send_result_t run_attempt(const char *pin, wps_scan_phase_t phase)
{
    if (s_stop_requested) {
        return WPS_SEND_ERROR;
    }
    wps_air_cfg_t acfg;
    wps_air_cfg_default(&acfg, s_bssid, s_sta_mac, s_cfg.ssid, s_cfg.ssid_len);
    memcpy(acfg.uuid_e, s_uuid, WPS_UUID_LEN);
    acfg.first_half_only = (phase == WPS_SCAN_PHASE_FIRST);
    acfg.include_m7_settings = s_cfg.include_m7_settings;
    uint64_t now = (uint64_t)esp_timer_get_time();
    if (wps_air_start(&s_air, &acfg, pin, now, port_rng, NULL, port_tx, NULL) != AKN_OK) {
        return WPS_SEND_ERROR;
    }
    uint8_t frame[WPS_AIR_MAX_FRAME];
    while (!wps_air_terminal(&s_air)) {
        if (s_stop_requested) {
            wps_air_stop(&s_air, (uint64_t)esp_timer_get_time());
            break;
        }
        s_stage = s_air.state;
        size_t len = 0u;
        while (rx_pop(frame, &len)) {
            (void)wps_air_on_rx(&s_air, frame, len, (uint64_t)esp_timer_get_time());
            s_stage = s_air.state;
            if (wps_air_terminal(&s_air)) {
                break;
            }
        }
        if (wps_air_terminal(&s_air)) {
            break;
        }
        (void)wps_air_tick(&s_air, (uint64_t)esp_timer_get_time());
        s_stage = s_air.state;
        if (wps_air_terminal(&s_air)) {
            break;
        }
        vTaskDelay(pdMS_TO_TICKS(WPS_AIR_POLL_DELAY_MS));
    }
    wps_air_report_t rep;
    wps_air_report(&s_air, &rep);
    s_stage = rep.state;
    s_last_outcome = rep.outcome;
    s_last_reason = rep.reason;
    s_rx_frames += rep.rx_frames;
    s_rx_bad += rep.rx_bad;
    if (rep.outcome == WPS_AIR_OUTCOME_SUCCESS) {
        s_have_result = true;
        memcpy(s_res_pin, rep.pin, WPS_PIN_LEN);
        s_res_pin[WPS_PIN_LEN] = '\0';
        memcpy(s_res_ssid, rep.ssid, rep.ssid_len);
        s_res_ssid[rep.ssid_len] = '\0';
        memcpy(s_res_psk, rep.psk, rep.psk_len);
        s_res_psk[rep.psk_len] = '\0';
        s_res_auth = rep.auth_type;
        s_res_encr = rep.encr_type;
    }
    wps_send_result_t sr = WPS_SEND_ERROR;
    bool ap_lock = false;
    wps_air_scan_feedback(&rep, &sr, &ap_lock);
    if (ap_lock) {
        s_ap_lockout_pending = true;
    }
    return sr;
}

static wps_send_result_t scan_send_cb(void *ctx, const char *pin, wps_scan_phase_t phase,
                                      uint32_t index)
{
    (void)ctx;
    (void)index;
    return run_attempt(pin, phase);
}

akn_err_t akn_wps_air_port_start(const akn_wps_air_port_cfg_t *cfg)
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
    s_rx_frames = 0u;
    s_rx_bad = 0u;
    s_ap_lockout_pending = false;
    s_ap_locked = false;
    s_have_result = false;
    memset(s_res_pin, 0, sizeof s_res_pin);
    memset(s_res_ssid, 0, sizeof s_res_ssid);
    memset(s_res_psk, 0, sizeof s_res_psk);
    s_res_auth = 0u;
    s_res_encr = 0u;
    s_stop_requested = false;
    s_single_mode = false;
    wipe_single_pin();
    s_single_attempted = false;
    s_single_started_us = 0u;
    s_stage = WPS_AIR_STATE_IDLE;
    s_last_outcome = WPS_AIR_OUTCOME_NONE;
    s_last_reason = WPS_AIR_REASON_NONE;
    esp_fill_random(s_uuid, sizeof s_uuid);
    wps_air_init(&s_air);
    wps_scan_init(&s_scan);
    akn_err_t err = wps_scan_start(&s_scan, &sc, (uint64_t)esp_timer_get_time());
    if (err != AKN_OK) {
        return err;
    }
    s_state = AKN_WPS_AIR_PORT_RUNNING;
    return AKN_OK;
}

akn_err_t akn_wps_air_port_start_single(const akn_wps_air_port_cfg_t *cfg, const char *pin)
{
    if (cfg == NULL || pin == NULL) {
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
    bool trivial = false;
    if (wps_pin_validate(pin, WPS_PIN_LEN, &trivial) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    (void)trivial;
    wps_scan_cfg_t sc = cfg->scan_cfg;
    if (sc.max_failures == 0u && sc.max_lockouts == 0u && sc.backoff_base_ms == 0u) {
        wps_scan_cfg_default(&sc);
    }
    if (wps_scan_cfg_validate(&sc) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    s_cfg = *cfg;
    s_cfg.scan_cfg = sc;
    s_rx_frames = 0u;
    s_rx_bad = 0u;
    s_ap_lockout_pending = false;
    s_ap_locked = false;
    s_have_result = false;
    memset(s_res_pin, 0, sizeof s_res_pin);
    memset(s_res_ssid, 0, sizeof s_res_ssid);
    memset(s_res_psk, 0, sizeof s_res_psk);
    s_res_auth = 0u;
    s_res_encr = 0u;
    s_stop_requested = false;
    s_single_mode = true;
    memcpy(s_single_pin, pin, WPS_PIN_LEN);
    s_single_pin[WPS_PIN_LEN] = '\0';
    s_single_attempted = false;
    s_single_started_us = (uint64_t)esp_timer_get_time();
    s_stage = WPS_AIR_STATE_IDLE;
    s_last_outcome = WPS_AIR_OUTCOME_NONE;
    s_last_reason = WPS_AIR_REASON_NONE;
    esp_fill_random(s_uuid, sizeof s_uuid);
    wps_air_init(&s_air);
    wps_scan_init(&s_scan);
    s_state = AKN_WPS_AIR_PORT_RUNNING;
    return AKN_OK;
}

static bool step_single(void)
{
    if (s_stop_requested) {
        finish_stop();
        return false;
    }
    s_single_attempted = true;
    s_in_step = true;
    wps_send_result_t sr = run_attempt(s_single_pin, WPS_SCAN_PHASE_SECOND);
    (void)sr;
    s_in_step = false;
    if (s_stop_requested) {
        finish_stop();
        return false;
    }
    switch (s_last_outcome) {
        case WPS_AIR_OUTCOME_SUCCESS:
            s_state = s_have_result ? AKN_WPS_AIR_PORT_FOUND : AKN_WPS_AIR_PORT_ERROR;
            break;
        case WPS_AIR_OUTCOME_AP_LOCKED:
            s_ap_locked = true;
            s_state = AKN_WPS_AIR_PORT_LOCKED;
            break;
        case WPS_AIR_OUTCOME_PIN_FAILED:
        case WPS_AIR_OUTCOME_TIMEOUT:
            s_state = AKN_WPS_AIR_PORT_EXHAUSTED;
            break;
        case WPS_AIR_OUTCOME_STOPPED:
            s_state = AKN_WPS_AIR_PORT_STOPPED;
            break;
        case WPS_AIR_OUTCOME_ERROR:
        case WPS_AIR_OUTCOME_NONE:
        case WPS_AIR_OUTCOME_HALF_FOUND:
            s_state = AKN_WPS_AIR_PORT_ERROR;
            break;
    }
    wipe_single_pin();
    radio_down();
    return false;
}

bool akn_wps_air_port_step(void)
{
    if (s_state != AKN_WPS_AIR_PORT_RUNNING) {
        return false;
    }
    if (s_single_mode) {
        return step_single();
    }
    s_in_step = true;
    uint64_t now = (uint64_t)esp_timer_get_time();
    akn_err_t err = wps_scan_tick(&s_scan, now, scan_send_cb, NULL);
    s_in_step = false;
    if (s_stop_requested) {
        finish_stop();
        return false;
    }
    if (s_ap_lockout_pending) {
        s_ap_lockout_pending = false;
        s_ap_locked = true;
        if (s_scan.state == WPS_SCAN_ITERATE || s_scan.state == WPS_SCAN_BACKOFF) {
            (void)wps_scan_ap_lockout(&s_scan, (uint64_t)esp_timer_get_time());
        }
    }
    (void)err;
    switch (s_scan.state) {
        case WPS_SCAN_ITERATE:
        case WPS_SCAN_BACKOFF:
            s_state = AKN_WPS_AIR_PORT_RUNNING;
            return true;
        case WPS_SCAN_DONE:
            s_state = (s_scan.stop_reason == WPS_SCAN_STOP_FOUND)
                          ? AKN_WPS_AIR_PORT_FOUND
                          : AKN_WPS_AIR_PORT_EXHAUSTED;
            radio_down();
            return false;
        case WPS_SCAN_LOCKED:
            s_state = AKN_WPS_AIR_PORT_LOCKED;
            if (s_scan.stop_reason == WPS_SCAN_STOP_AP_LOCKED) {
                s_ap_locked = true;
            }
            radio_down();
            return false;
        case WPS_SCAN_STOPPED:
            s_state = AKN_WPS_AIR_PORT_STOPPED;
            radio_down();
            return false;
        case WPS_SCAN_ERROR:
            s_state = AKN_WPS_AIR_PORT_ERROR;
            radio_down();
            return false;
        case WPS_SCAN_IDLE:
            s_state = AKN_WPS_AIR_PORT_IDLE;
            return false;
    }
    return false;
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
    out->attempted = s_scan.attempted;
    out->sent = s_scan.sent;
    out->tx_frames = s_tx_ok;
    out->tx_errors = s_tx_err;
    out->rx_frames = s_rx_frames;
    out->rx_bad = s_rx_bad;
    if (s_single_mode) {
        uint64_t now = (uint64_t)esp_timer_get_time();
        out->elapsed_ms = (now >= s_single_started_us)
                              ? (now - s_single_started_us) / 1000u
                              : 0u;
        out->attempted = s_single_attempted ? 1u : 0u;
        out->sent = s_single_attempted ? 1u : 0u;
    } else {
        out->elapsed_ms = wps_scan_elapsed_ms(&s_scan);
        out->candidate_index = s_scan.index;
        out->first_half = s_scan.first_half;
        out->consecutive_failures = s_scan.consecutive_failures;
        out->lockout_count = s_scan.lockout_count;
    }
    out->stage = s_stage;
    out->last_outcome = s_last_outcome;
    out->last_reason = s_last_reason;
    if (s_state == AKN_WPS_AIR_PORT_RUNNING && s_scan.state == WPS_SCAN_BACKOFF) {
        uint64_t now = (uint64_t)esp_timer_get_time();
        uint64_t rem = (s_scan.backoff_until_us > now) ? (s_scan.backoff_until_us - now) / 1000u
                                                       : 0u;
        out->retry_after_ms = (uint32_t)rem;
    } else if (s_state == AKN_WPS_AIR_PORT_LOCKED) {
        out->retry_after_ms = s_cfg.scan_cfg.backoff_base_ms;
    }
    out->have_result = s_have_result &&
                       s_state == AKN_WPS_AIR_PORT_FOUND;
    if (out->have_result) {
        memcpy(out->pin, s_res_pin, sizeof out->pin);
        memcpy(out->ssid, s_res_ssid, sizeof out->ssid);
        memcpy(out->psk, s_res_psk, sizeof out->psk);
        out->auth_type = s_res_auth;
        out->encr_type = s_res_encr;
    }
}
