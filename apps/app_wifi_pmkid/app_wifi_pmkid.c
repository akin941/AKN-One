/*
 * app_wifi_pmkid.c — Wi-Fi PMKID / EAPOL 4-way capture, trigger and export
 * (TASKS.md AKN-0009, ADR-0060, SECURITY_SCOPE §3.1/§4.3/§8). Flow: pick a
 * survey AP, choose the channel and passive or trigger mode (trigger sends a
 * short bounded deauth burst through the AKN-0006 wrapper, with the same
 * confirmation language), confirm with the target BSSID/SSID/channel and the
 * single-radio note, then capture EAPOL-Key frames on that channel.
 *
 * Passive mode listens through the receive service pinned to the target
 * channel (akn_wifi_pin_channel + akn_wifi_capture_visit); trigger mode stops
 * the survey first, opens the attack port on the channel, enables monitor
 * capture, sends the bounded deauth burst and polls the RX queue. A PMKID
 * KDE in M1 or a pairable M1–M4 handshake completes the run: the app writes
 * captures/<ssid>_<bssid4>_<pmkid|hs>_NNNN.{22000,pcap} through pmkid_store
 * (read back and validated) and shows the capture type and export path.
 * Offline cracking is a PC task and is stated on screen; the single radio
 * cannot run capture/trigger and AP mode together.
 *
 * SSIDs, BSSIDs, MACs, PMKIDs, MICs and EAPOL bytes are drawn on screen and
 * written to the user's storage only: console logs carry counts, mode/type
 * labels, channels and error names.
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "akn_app.h"
#include "akn_buzzer.h"
#include "akn_diag.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "akn_wifi.h"
#include "akn_wifi_attack_port.h"
#include "capture_tick.h"
#include "eapol_core.h"
#include "gfx_font.h"
#include "pmkid_store.h"
#include "survey.h"
#include "trigger_ctrl.h"
#include "ui_dialog.h"

#define TRIGGER_INTERVAL_MS 250u
#define TRIGGER_GRACE_US   3000000u
#define TX_FAIL_HINT "(radio mode/policy)"
static const uint32_t k_trigger_durations_ms[] = {1000u, 2000u, 3000u};
#define TRIGGER_DURATION_COUNT 3u
#define TRIGGER_DURATION_DEFAULT 1u /* 2 s */

typedef enum {
    MODE_SETUP = 0,
    MODE_RUNNING,
    MODE_STOPPED,
} app_mode_t;

typedef enum {
    ROW_TARGET = 0,
    ROW_CHANNEL,
    ROW_MODE,
    ROW_TRIGGER,
    ROW_START,
    ROW_COUNT
} setup_row_t;

typedef enum {
    CAP_MODE_PASSIVE = 0,
    CAP_MODE_TRIGGER = 1,
} capture_mode_t;

typedef enum {
    STOP_NONE = 0,
    STOP_USER,
    STOP_CAPTURED,
    STOP_DONE,
    STOP_ERROR,
} pmkid_stop_reason_t;

typedef struct {
    uint8_t bssid[6];
    uint8_t ssid[WIFI_AP_SSID_MAX];
    uint8_t ssid_len;
    uint8_t channel;
    bool has_client;
    uint8_t client[6];
} pmkid_target_t;

static akn_screen_t s_screen;
static app_mode_t s_mode;
static bool s_wifi_started;
static bool s_wifi_pinned;

/* Survey snapshot and filtered target list (PSRAM, linker.lf). */
static wifi_survey_t s_survey;
static pmkid_target_t s_targets[WIFI_SURVEY_MAX_AP];
static size_t s_target_count;
static size_t s_target_sel;

/* Setup state. */
static size_t s_setup_row;
static uint8_t s_channel;
static capture_mode_t s_cap_mode;
static size_t s_trigger_sel;
static char s_val[40];

/* Running capture state. */
static bool s_running;
static pmkid_target_t s_target;
static capture_mode_t s_run_mode;
static uint32_t s_run_trigger_ms;
static bool s_run_has_client;
static uint64_t s_listen_until_us;
static EXT_RAM_BSS_ATTR trigger_ctrl_t s_trigger;
static bool s_trigger_active;
static bool s_port_open;
static EXT_RAM_BSS_ATTR eapol_handshake_t s_hs;
static uint64_t s_last_ring_ts;
static uint32_t s_frames_seen;
static uint32_t s_eapol_seen;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;
static bool s_tx_warn;
static char s_tx_warn_line[40];
static bool s_record_ready;
static bool s_export_waiting;
static pmkid_stop_reason_t s_stop_reason;
static pmkid_export_job_t s_job; /* PSRAM via linker.lf */
static akn_wifi_attack_rx_frame_t s_rx_frame; /* PSRAM via linker.lf */

/* ---- helpers ----------------------------------------------------------------------------- */

static void alert(const char *title, const char *text)
{
    (void)akn_ui_dialog_alert(title, text, NULL, NULL);
}

static void alert_error(const char *title, const char *what, akn_err_t err)
{
    char msg[64];
    (void)snprintf(msg, sizeof msg, "%s: %s", what, akn_err_str(err));
    alert(title, msg);
}

static void refresh_tx_stats(void)
{
    akn_wifi_attack_port_stats_t st;
    akn_wifi_attack_port_stats(&st);
    s_tx_ok = st.tx_ok;
    s_tx_err = st.tx_err;
}

static void note_tx_failure(akn_err_t err)
{
    if (s_tx_warn) {
        return;
    }
    s_tx_warn = true;
    (void)snprintf(s_tx_warn_line, sizeof s_tx_warn_line, "TX failing: %s", akn_err_str(err));
    AKN_LOGW("pmkid", "TX failing: %s (radio mode/policy)", akn_err_str(err));
}

static void invalidate_all(void)
{
    akn_ui_invalidate(&s_screen, akn_ui_content_rect());
}

static void fit_ascii(char *text, int16_t cols)
{
    if (cols < 0 || strlen(text) <= (size_t)cols) {
        return;
    }
    text[cols] = '\0';
}

static void ssid_to_text(const uint8_t *ssid, uint8_t len, char *out, size_t n)
{
    if (n == 0u) {
        return;
    }
    size_t o = 0u;
    for (uint8_t i = 0u; i < len && o + 1u < n; i++) {
        uint8_t c = ssid[i];
        out[o++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '.';
    }
    out[o] = '\0';
}

static void mac_text(const uint8_t mac[6], char *out, size_t n)
{
    (void)snprintf(out, n, "%02x:%02x:%02x:%02x:%02x:%02x", mac[0], mac[1], mac[2], mac[3],
                   mac[4], mac[5]);
}

static void ssid_preview(const pmkid_target_t *t, char *out, size_t n, size_t max_chars)
{
    char full[WIFI_AP_SSID_MAX + 1u];
    ssid_to_text(t->ssid, t->ssid_len, full, sizeof full);
    if (strlen(full) <= max_chars) {
        (void)snprintf(out, n, "%s", full);
    } else {
        (void)snprintf(out, n, "%.*s..", (int)max_chars, full);
    }
}

static const char *stop_reason_str(pmkid_stop_reason_t r)
{
    switch (r) {
        case STOP_NONE:
            return "none";
        case STOP_USER:
            return "user";
        case STOP_CAPTURED:
            return "captured";
        case STOP_DONE:
            return "no handshake";
        case STOP_ERROR:
            return "error";
    }
    return "none";
}

/* ---- survey list ------------------------------------------------------------------------- */

static void survey_refresh(void)
{
    size_t old_sel = s_target_sel;
    akn_wifi_survey_copy(&s_survey);
    size_t count = 0u;
    size_t n = survey_ap_count(&s_survey);
    for (size_t i = 0u; i < n && count < WIFI_SURVEY_MAX_AP; i++) {
        const wifi_ap_t *ap = survey_ap_at(&s_survey, i);
        if (ap == NULL || ap->hidden || ap->ssid_len == 0u ||
            ap->ssid_len > WIFI_AP_SSID_MAX || ap->channel < 1u || ap->channel > 14u) {
            continue;
        }
        pmkid_target_t *e = &s_targets[count++];
        memset(e, 0, sizeof(*e));
        memcpy(e->bssid, ap->bssid, 6u);
        memcpy(e->ssid, ap->ssid, ap->ssid_len);
        e->ssid_len = ap->ssid_len;
        e->channel = ap->channel;
        if (ap->client_count > 0u) {
            e->has_client = true;
            memcpy(e->client, ap->clients[0], 6u);
        }
    }
    s_target_count = count;
    if (count == 0u) {
        s_target_sel = 0u;
    } else if (old_sel < count) {
        s_target_sel = old_sel;
    } else {
        s_target_sel = 0u;
    }
}

/* ---- setup ------------------------------------------------------------------------------- */

static const char *mode_label(capture_mode_t m)
{
    return m == CAP_MODE_TRIGGER ? "Trigger" : "Passive";
}

static const char *setup_value(size_t row)
{
    switch (row) {
        case ROW_TARGET:
            if (s_target_count == 0u) {
                return "none";
            }
            ssid_preview(&s_targets[s_target_sel], s_val, sizeof s_val, 14u);
            return s_val;
        case ROW_CHANNEL:
            (void)snprintf(s_val, sizeof s_val, "ch %u", (unsigned)s_channel);
            return s_val;
        case ROW_MODE:
            return mode_label(s_cap_mode);
        case ROW_TRIGGER:
            if (s_cap_mode != CAP_MODE_TRIGGER) {
                return "-";
            }
            (void)snprintf(s_val, sizeof s_val, "%lus",
                           (unsigned long)(k_trigger_durations_ms[s_trigger_sel] / 1000u));
            return s_val;
        case ROW_START:
            return "OK";
        case ROW_COUNT:
            break;
    }
    return "";
}

static void draw_footer(gfx_surface_t *s, gfx_rect_t c)
{
    int16_t y2 = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    int16_t y1 = (int16_t)(y2 - 12);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y1, "single radio: no AP mode",
                   AKN_THEME_FG, AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y2, "cracking is a PC task",
                   AKN_THEME_FG, AKN_THEME_BG, true);
}

static void setup_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    static const char *const k_labels[ROW_COUNT] = {"Target", "Channel", "Mode", "Trigger",
                                                    "Start capture"};
    int16_t w = c.w;
    for (size_t i = 0u; i < ROW_COUNT; i++) {
        bool selected = i == s_setup_row;
        uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        int16_t y = (int16_t)(AKN_THEME_STATUSBAR_H + (int16_t)i * AKN_THEME_ROW_H);
        if (selected) {
            gfx_fill(s, (gfx_rect_t){0, y, w, AKN_THEME_ROW_H}, bg);
        }
        int16_t ty = (int16_t)(y + AKN_THEME_ROW_TEXT_Y);
        (void)gfx_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, ty, k_labels[i], fg, bg, true);
        const char *value = setup_value(i);
        int16_t vx = (int16_t)(w - AKN_THEME_TEXT_X - gfx_text_width(&gfx_font_mono16, value));
        (void)gfx_text(s, &gfx_font_mono16, vx, ty, value, fg, bg, true);
    }
    draw_footer(s, c);
}

static bool row_adjust(size_t row, int dir)
{
    switch (row) {
        case ROW_TARGET: {
            if (s_target_count == 0u) {
                return false;
            }
            size_t n = s_target_count;
            s_target_sel = (dir > 0) ? (s_target_sel + 1u) % n : (s_target_sel + n - 1u) % n;
            uint8_t ch = s_targets[s_target_sel].channel;
            if (ch >= 1u && ch <= 14u) {
                s_channel = ch;
            }
            AKN_LOGI("pmkid", "target selected ch=%u", (unsigned)s_channel);
            return true;
        }
        case ROW_CHANNEL:
            if (dir > 0) {
                s_channel = (s_channel >= 14u) ? 1u : (uint8_t)(s_channel + 1u);
            } else {
                s_channel = (s_channel <= 1u) ? 14u : (uint8_t)(s_channel - 1u);
            }
            AKN_LOGI("pmkid", "channel %u", (unsigned)s_channel);
            return true;
        case ROW_MODE:
            s_cap_mode = (s_cap_mode == CAP_MODE_PASSIVE) ? CAP_MODE_TRIGGER : CAP_MODE_PASSIVE;
            AKN_LOGI("pmkid", "mode %s", s_cap_mode == CAP_MODE_TRIGGER ? "trigger" : "passive");
            return true;
        case ROW_TRIGGER:
            if (s_cap_mode != CAP_MODE_TRIGGER) {
                return false;
            }
            s_trigger_sel = (dir > 0) ? (s_trigger_sel + 1u) % TRIGGER_DURATION_COUNT
                                      : (s_trigger_sel + TRIGGER_DURATION_COUNT - 1u) %
                                            TRIGGER_DURATION_COUNT;
            AKN_LOGI("pmkid", "trigger %lus",
                     (unsigned long)(k_trigger_durations_ms[s_trigger_sel] / 1000u));
            return true;
        case ROW_START:
        case ROW_COUNT:
            return false;
    }
    return false;
}

/* ---- capture state ----------------------------------------------------------------------- */

static void reset_capture_state(void)
{
    memset(&s_job, 0, sizeof s_job);
    memset(&s_trigger, 0, sizeof s_trigger);
    eapol_handshake_init(&s_hs);
    s_last_ring_ts = 0u;
    s_frames_seen = 0u;
    s_eapol_seen = 0u;
    s_tx_ok = 0u;
    s_tx_err = 0u;
    s_tx_warn = false;
    s_tx_warn_line[0] = '\0';
    s_record_ready = false;
    s_export_waiting = false;
    s_trigger_active = false;
    s_listen_until_us = 0u;
    s_stop_reason = STOP_NONE;
    pmkid_store_reset();
}

static void add_pcap_frame(const uint8_t *data, size_t len, size_t wire_len, int8_t rssi,
                           uint8_t channel, uint64_t ts)
{
    if (s_job.frame_count >= PMKID_STORE_PCAP_FRAMES || len == 0u ||
        len > WIFI_CAPTURE_FRAME_MAX) {
        return;
    }
    wifi_capture_frame_t *f = &s_job.frames[s_job.frame_count];
    memset(f, 0, sizeof(*f));
    f->timestamp_us = ts;
    f->len = (uint16_t)len;
    if (wire_len < len) {
        wire_len = len;
    }
    f->wire_len = wire_len > 0xFFFFu ? (uint16_t)0xFFFFu : (uint16_t)wire_len;
    f->rssi = rssi;
    f->channel = channel;
    f->truncated = false;
    memcpy(f->data, data, len);
    s_job.frame_count++;
}

static void prepare_export(bool handshake, const uint8_t ap[6], const uint8_t sta[6],
                           const uint8_t pmkid_or_mic[16], const uint8_t anonce[EAPOL_NONCE_LEN],
                           const uint8_t *eapol, uint16_t eapol_len, uint8_t message_pair)
{
    s_job.handshake = handshake;
    memcpy(s_job.ssid, s_target.ssid, s_target.ssid_len);
    s_job.ssid_len = s_target.ssid_len;
    memcpy(s_job.bssid, ap, 6u);
    memcpy(s_job.sta, sta, 6u);
    memcpy(s_job.pmkid_or_mic, pmkid_or_mic, 16u);
    if (handshake) {
        memcpy(s_job.anonce, anonce, EAPOL_NONCE_LEN);
        s_job.message_pair = message_pair;
        memcpy(s_job.eapol, eapol, eapol_len);
        s_job.eapol_len = eapol_len;
    }
    s_record_ready = true;
}

static void process_frame(const uint8_t *data, size_t len, size_t wire_len, int8_t rssi,
                          uint8_t channel, uint64_t ts, bool truncated)
{
    if (s_record_ready || truncated) {
        return;
    }
    s_frames_seen++;
    eapol_key_t k;
    if (eapol_parse_frame(data, len, &k) != AKN_OK) {
        return;
    }
    if (memcmp(k.ap, s_target.bssid, 6u) != 0) {
        return;
    }
    s_eapol_seen++;
    add_pcap_frame(data, len, wire_len, rssi, channel, ts);
    if (k.has_pmkid) {
        prepare_export(false, k.ap, k.sta, k.pmkid, s_job.anonce, s_job.eapol, 0u, 0u);
        AKN_LOGI("pmkid", "captured type=pmkid");
        return;
    }
    if (!eapol_handshake_add(&s_hs, &k)) {
        return;
    }
    eapol_pair_t pair;
    if (eapol_handshake_export(&s_hs, &pair)) {
        prepare_export(true, pair.ap, pair.sta, pair.mic, pair.anonce, pair.eapol, pair.eapol_len,
                       pair.message_pair);
        AKN_LOGI("pmkid", "captured type=hs pair=%02x", (unsigned)pair.message_pair);
    }
}

static bool visit_ring_frame(const wifi_capture_frame_t *f, void *ctx)
{
    (void)ctx;
    if (s_record_ready) {
        return false;
    }
    if (f->timestamp_us <= s_last_ring_ts) {
        return true;
    }
    s_last_ring_ts = f->timestamp_us;
    process_frame(f->data, f->len, f->wire_len, f->rssi, f->channel, f->timestamp_us,
                  f->truncated);
    return !s_record_ready;
}

static void drain_rx_queue(void)
{
    for (unsigned i = 0u; i < 16u && !s_record_ready; i++) {
        if (!akn_wifi_attack_rx_poll(&s_rx_frame)) {
            break;
        }
        process_frame(s_rx_frame.data, s_rx_frame.len, s_rx_frame.wire_len, s_rx_frame.rssi,
                      s_rx_frame.channel, s_rx_frame.timestamp_us, s_rx_frame.truncated);
    }
}

static akn_err_t trigger_tx(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    return akn_wifi_attack_tx(frame, len);
}

/* ---- start / stop ------------------------------------------------------------------------ */

static void finish_run(pmkid_stop_reason_t reason)
{
    if (!s_running) {
        return;
    }
    refresh_tx_stats();
    s_running = false;
    uint64_t now = akn_hal_now_us();
    if (s_trigger_active) {
        (void)trigger_ctrl_stop(&s_trigger, now, DEAUTH_STOP_USER);
        s_trigger_active = false;
    }
    if (s_run_mode == CAP_MODE_TRIGGER) {
        if (s_port_open) {
            akn_wifi_attack_close();
            s_port_open = false;
        }
    } else if (s_wifi_pinned) {
        akn_wifi_pin_channel(0u);
        s_wifi_pinned = false;
    }
    s_export_waiting = false;
    if (s_record_ready) {
        akn_err_t err = pmkid_store_submit(&s_job);
        if (err == AKN_OK) {
            err = akn_app_worker_start(pmkid_store_worker, NULL);
            if (err == AKN_OK) {
                s_export_waiting = true;
            } else {
                AKN_LOGW("pmkid", "export start failed: %s", akn_err_str(err));
            }
        } else {
            AKN_LOGW("pmkid", "export submit failed: %s", akn_err_str(err));
        }
    }
    if (s_export_waiting && !pmkid_store_worker_active()) {
        s_export_waiting = false;
    }
    if (!s_export_waiting) {
        capture_tick_stop();
    }
    s_stop_reason = reason;
    s_mode = MODE_STOPPED;
    pmkid_store_stats_t st;
    pmkid_store_stats(&st);
    AKN_LOGI("pmkid", "stop reason=%s frames=%lu eapol=%lu saved=%lu failed=%lu",
             stop_reason_str(reason), (unsigned long)s_frames_seen, (unsigned long)s_eapol_seen,
             (unsigned long)st.saved, (unsigned long)st.failed);
    invalidate_all();
}

static void start_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("pmkid", "start cancelled");
        return;
    }
    if (s_target_count == 0u) {
        alert("No target AP", "Run the survey first.");
        return;
    }
    s_target = s_targets[s_target_sel];
    s_run_mode = s_cap_mode;
    s_run_trigger_ms = k_trigger_durations_ms[s_trigger_sel];
    s_run_has_client = s_target.has_client;
    reset_capture_state();
    uint64_t now = akn_hal_now_us();
    akn_err_t err;

    if (s_run_mode == CAP_MODE_TRIGGER) {
        if (s_wifi_started) {
            akn_wifi_stop(); /* single radio: the survey listener yields */
            s_wifi_started = false;
        }
        err = akn_wifi_attack_open(s_channel);
        if (err != AKN_OK) {
            AKN_LOGW("pmkid", "radio open failed: %s", akn_err_str(err));
            alert_error("Capture error", "radio error", err);
            return;
        }
        s_port_open = true;
        refresh_tx_stats();
        err = akn_wifi_attack_monitor(1);
        if (err != AKN_OK) {
            akn_wifi_attack_close();
            s_port_open = false;
            AKN_LOGW("pmkid", "monitor failed: %s", akn_err_str(err));
            alert_error("Capture error", "monitor error", err);
            return;
        }
        trigger_cfg_t cfg;
        memset(&cfg, 0, sizeof cfg);
        memcpy(cfg.bssid.a, s_target.bssid, 6u);
        if (s_run_has_client) {
            cfg.broadcast = false;
            memcpy(cfg.client.a, s_target.client, 6u);
        } else {
            cfg.broadcast = true;
        }
        cfg.channel = s_channel;
        cfg.interval_ms = TRIGGER_INTERVAL_MS;
        cfg.duration_ms = s_run_trigger_ms;
        trigger_ctrl_init(&s_trigger);
        err = trigger_ctrl_confirm(&s_trigger, &cfg);
        if (err != AKN_OK) {
            akn_wifi_attack_close();
            s_port_open = false;
            AKN_LOGW("pmkid", "trigger refused: %s", akn_err_str(err));
            alert_error("Invalid setup", "setup error", err);
            return;
        }
        err = trigger_ctrl_start(&s_trigger, now);
        if (err != AKN_OK) {
            akn_wifi_attack_close();
            s_port_open = false;
            AKN_LOGW("pmkid", "trigger start failed: %s", akn_err_str(err));
            alert_error("Capture error", "start error", err);
            return;
        }
        s_trigger_active = true;
    } else {
        if (!s_wifi_started) {
            err = akn_wifi_start();
            if (err != AKN_OK) {
                AKN_LOGW("pmkid", "survey radio failed: %s", akn_err_str(err));
                alert_error("Capture error", "radio error", err);
                return;
            }
            s_wifi_started = true;
        }
        akn_wifi_pin_channel(s_channel);
        s_wifi_pinned = true;
    }
    err = capture_tick_start();
    if (err != AKN_OK) {
        if (s_run_mode == CAP_MODE_TRIGGER) {
            (void)trigger_ctrl_stop(&s_trigger, now, DEAUTH_STOP_ERROR);
            if (s_port_open) {
                akn_wifi_attack_close();
                s_port_open = false;
            }
        } else if (s_wifi_pinned) {
            akn_wifi_pin_channel(0u);
            s_wifi_pinned = false;
        }
        AKN_LOGW("pmkid", "timer failed: %s", akn_err_str(err));
        alert_error("Timer error", "timer error", err);
        return;
    }
    s_running = true;
    s_mode = MODE_RUNNING;
    AKN_LOGI("pmkid", "start mode=%s ch=%u dur=%lu",
             s_run_mode == CAP_MODE_TRIGGER ? "trigger" : "passive", (unsigned)s_channel,
             (unsigned long)(s_run_trigger_ms / 1000u));
    invalidate_all();
}

static void setup_activate(void);

static void ask_start(void)
{
    if (s_target_count == 0u) {
        alert("No target AP", "Run the survey first.");
        return;
    }
    const pmkid_target_t *t = &s_targets[s_target_sel];
    char ssid[WIFI_AP_SSID_MAX + 1u];
    ssid_to_text(t->ssid, t->ssid_len, ssid, sizeof ssid);
    char ssid_show[24];
    if (strlen(ssid) > 17u) {
        (void)snprintf(ssid_show, sizeof ssid_show, "%.17s...", ssid);
    } else {
        (void)snprintf(ssid_show, sizeof ssid_show, "%.23s", ssid);
    }
    char bssid[20];
    mac_text(t->bssid, bssid, sizeof bssid);
    char msg[160];
    if (s_cap_mode == CAP_MODE_TRIGGER) {
        (void)snprintf(msg, sizeof msg,
                       "SSID %s ch=%u\nBSSID %s\nbounded deauth %lus %s\n"
                       "WPA3/802.11w PMF blocks deauth\nsame radio: no AP mode",
                       ssid_show, (unsigned)s_channel, bssid,
                       (unsigned long)(k_trigger_durations_ms[s_trigger_sel] / 1000u),
                       t->has_client ? "client" : "bcast");
    } else {
        (void)snprintf(msg, sizeof msg,
                       "SSID %s ch=%u\nBSSID %s\npassive capture (no TX)\n"
                       "same radio: no AP mode",
                       ssid_show, (unsigned)s_channel, bssid);
    }
    AKN_LOGI("pmkid", "confirm mode=%s ch=%u dur=%lu",
             s_cap_mode == CAP_MODE_TRIGGER ? "trigger" : "passive", (unsigned)s_channel,
             (unsigned long)(k_trigger_durations_ms[s_trigger_sel] / 1000u));
    (void)akn_ui_dialog_confirm("Start capture?", msg, start_confirmed, NULL);
}

/* ---- running / stopped screens ----------------------------------------------------------- */

static void draw_line(gfx_surface_t *s, int16_t x, int16_t y, int16_t cols, const char *text,
                      uint16_t fg)
{
    char line[96];
    (void)snprintf(line, sizeof line, "%s", text);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, fg, AKN_THEME_BG, true);
}

static void draw_status_lines(akn_screen_t *self, gfx_surface_t *s, bool running)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char ssid[WIFI_AP_SSID_MAX + 1u];
    char bssid[20];

    if (running) {
        if (s_run_mode == CAP_MODE_TRIGGER) {
            (void)snprintf(line, sizeof line, "TRIGGER ch=%u %lus", (unsigned)s_channel,
                           (unsigned long)(s_run_trigger_ms / 1000u));
        } else {
            (void)snprintf(line, sizeof line, "CAPTURE ch=%u passive", (unsigned)s_channel);
        }
        draw_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    } else {
        draw_line(s, x, y, cols, "CAPTURE stopped", AKN_THEME_ACCENT);
    }
    y = (int16_t)(y + 12);
    if (!running) {
        (void)snprintf(line, sizeof line, "STOPPED: %s", stop_reason_str(s_stop_reason));
        draw_line(s, x, y, cols, line,
                  s_stop_reason == STOP_ERROR ? AKN_THEME_ERROR : AKN_THEME_FG);
        y = (int16_t)(y + 12);
    }
    ssid_to_text(s_target.ssid, s_target.ssid_len, ssid, sizeof ssid);
    (void)snprintf(line, sizeof line, "SSID %s", ssid);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    mac_text(s_target.bssid, bssid, sizeof bssid);
    (void)snprintf(line, sizeof line, "BSSID %s", bssid);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "frames %lu eapol %lu", (unsigned long)s_frames_seen,
                   (unsigned long)s_eapol_seen);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    if (s_record_ready) {
        (void)snprintf(line, sizeof line, "type %s", s_job.handshake ? "handshake" : "PMKID");
        draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    } else {
        draw_line(s, x, y, cols, "type -", AKN_THEME_FG);
    }
    y = (int16_t)(y + 12);

    pmkid_store_stats_t st;
    pmkid_store_stats(&st);
    if (st.saved > 0u) {
        draw_line(s, x, y, cols, "path captures/", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, st.last_name, AKN_THEME_ACTIVE);
        y = (int16_t)(y + 12);
    } else if (st.failed > 0u) {
        (void)snprintf(line, sizeof line, "save err: %s", akn_err_str(st.last_err));
        draw_line(s, x, y, cols, line, AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
    } else if (s_export_waiting) {
        draw_line(s, x, y, cols, "saving...", AKN_THEME_FG);
        y = (int16_t)(y + 12);
    } else {
        draw_line(s, x, y, cols, "path -", AKN_THEME_FG);
        y = (int16_t)(y + 12);
    }
    if (running) {
        if (s_trigger_active) {
            (void)snprintf(line, sizeof line, "deauth %lu/%lus",
                           (unsigned long)trigger_ctrl_frames_sent(&s_trigger),
                           (unsigned long)(s_run_trigger_ms / 1000u));
            draw_line(s, x, y, cols, line, AKN_THEME_FG);
            y = (int16_t)(y + 12);
        }
        if (s_run_mode == CAP_MODE_TRIGGER &&
            (s_trigger_active || s_tx_ok > 0u || s_tx_err > 0u)) {
            (void)snprintf(line, sizeof line, "TX ok: %lu  err: %lu", (unsigned long)s_tx_ok,
                           (unsigned long)s_tx_err);
            draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
            y = (int16_t)(y + 12);
        }
        if (s_tx_warn) {
            draw_line(s, x, y, cols, s_tx_warn_line, AKN_THEME_ERROR);
            y = (int16_t)(y + 12);
            draw_line(s, x, y, cols, TX_FAIL_HINT, AKN_THEME_ERROR);
            y = (int16_t)(y + 12);
        }
        draw_line(s, x, y, cols, "BACK stops now", AKN_THEME_FG);
    } else {
        if (s_run_mode == CAP_MODE_TRIGGER &&
            (s_tx_ok > 0u || s_tx_err > 0u || s_tx_warn)) {
            (void)snprintf(line, sizeof line, "TX ok: %lu  err: %lu", (unsigned long)s_tx_ok,
                           (unsigned long)s_tx_err);
            draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
            y = (int16_t)(y + 12);
        }
        if (s_tx_warn) {
            draw_line(s, x, y, cols, s_tx_warn_line, AKN_THEME_ERROR);
            y = (int16_t)(y + 12);
            draw_line(s, x, y, cols, TX_FAIL_HINT, AKN_THEME_ERROR);
            y = (int16_t)(y + 12);
        }
        draw_line(s, x, y, cols, "cracking is a PC task", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, "OK/BACK: setup", AKN_THEME_FG);
    }
    draw_footer(s, c);
}

static void running_render(akn_screen_t *self, gfx_surface_t *s)
{
    draw_status_lines(self, s, true);
}

static void stopped_render(akn_screen_t *self, gfx_surface_t *s)
{
    draw_status_lines(self, s, false);
}

/* ---- tick / events ----------------------------------------------------------------------- */

static void step_capture(void)
{
    if (s_mode == MODE_STOPPED) {
        if (s_export_waiting && !pmkid_store_worker_active()) {
            s_export_waiting = false;
            capture_tick_stop();
            invalidate_all();
        } else if (s_export_waiting) {
            invalidate_all();
        }
        return;
    }
    if (s_mode != MODE_RUNNING) {
        return;
    }
    uint64_t now = akn_hal_now_us();
    if (s_run_mode == CAP_MODE_TRIGGER) {
        drain_rx_queue();
        if (!s_record_ready && s_trigger_active) {
            akn_err_t err = trigger_ctrl_tick(&s_trigger, now, trigger_tx, NULL);
            refresh_tx_stats();
            if (err != AKN_OK) {
                note_tx_failure(err);
                finish_run(STOP_ERROR);
                return;
            }
            if (trigger_ctrl_state(&s_trigger) == DEAUTH_STATE_STOPPED) {
                s_trigger_active = false;
                deauth_stop_reason_t sr = trigger_ctrl_stop_reason(&s_trigger);
                if (sr == DEAUTH_STOP_ERROR || sr == DEAUTH_STOP_TIMEOUT) {
                    finish_run(STOP_ERROR);
                    return;
                }
                s_listen_until_us = now + TRIGGER_GRACE_US;
            }
        }
        if (s_record_ready) {
            finish_run(STOP_CAPTURED);
            return;
        }
        if (!s_trigger_active && s_listen_until_us != 0u && now >= s_listen_until_us) {
            finish_run(STOP_DONE);
            return;
        }
    } else {
        (void)akn_wifi_capture_visit(visit_ring_frame, NULL);
        if (s_record_ready) {
            finish_run(STOP_CAPTURED);
            return;
        }
    }
    invalidate_all();
}

static void setup_move(int dir)
{
    if (dir > 0) {
        s_setup_row = (s_setup_row + 1u) % ROW_COUNT;
    } else {
        s_setup_row = (s_setup_row + ROW_COUNT - 1u) % ROW_COUNT;
    }
    invalidate_all();
    akn_buzzer_click();
}

static void setup_activate(void)
{
    if (s_setup_row == ROW_START) {
        ask_start();
        return;
    }
    if (row_adjust(s_setup_row, 1)) {
        invalidate_all();
        akn_buzzer_click();
    } else {
        akn_buzzer_reject();
    }
}

static void return_to_setup(void)
{
    s_mode = MODE_SETUP;
    s_setup_row = ROW_TARGET;
    if (!s_wifi_started) {
        s_wifi_started = akn_wifi_start() == AKN_OK;
    }
    survey_refresh();
    invalidate_all();
}

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        if (s_mode == MODE_RUNNING || s_mode == MODE_STOPPED) {
            step_capture();
            return true;
        }
        return false;
    }
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_DIAG_SAMPLE) {
        if (s_mode == MODE_SETUP && s_wifi_started) {
            survey_refresh();
            invalidate_all();
            return true;
        }
        return false;
    }
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    const bool press_or_repeat =
        e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    const akn_key_t key = (akn_key_t)e->key.key;

    if (s_mode == MODE_RUNNING) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            finish_run(STOP_USER);
        }
        return true;
    }
    if (s_mode == MODE_STOPPED) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            return_to_setup();
        }
        return true;
    }
    if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
        if (!press_or_repeat) {
            return true;
        }
        setup_move(key == AKN_KEY_DOWN ? 1 : -1);
        return true;
    }
    if (key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) {
        if (!press_or_repeat) {
            return true;
        }
        if (row_adjust(s_setup_row, key == AKN_KEY_RIGHT ? 1 : -1)) {
            invalidate_all();
            akn_buzzer_click();
        } else {
            akn_buzzer_reject();
        }
        return true;
    }
    if (key == AKN_KEY_OK) {
        if (e->key.action != AKN_KEY_SHORT) {
            return true;
        }
        setup_activate();
        return true;
    }
    if (key == AKN_KEY_BACK) {
        if (e->key.action != AKN_KEY_SHORT) {
            return true;
        }
        return false; /* SETUP: akn_ui pops the app (on_stop closes everything) */
    }
    return true;
}

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    switch (s_mode) {
        case MODE_SETUP:
            setup_render(self, s);
            break;
        case MODE_RUNNING:
            running_render(self, s);
            break;
        case MODE_STOPPED:
            stopped_render(self, s);
            break;
    }
}

/* ---- app lifecycle ----------------------------------------------------------------------- */

static akn_err_t app_on_start(void **state)
{
    (void)state;
    memset(&s_survey, 0, sizeof s_survey);
    memset(s_targets, 0, sizeof s_targets);
    memset(&s_trigger, 0, sizeof s_trigger);
    memset(&s_job, 0, sizeof s_job);
    memset(&s_rx_frame, 0, sizeof s_rx_frame);
    pmkid_store_reset();
    s_screen = (akn_screen_t){
        .name = "WiFi PMKID/Handshake",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    s_mode = MODE_SETUP;
    s_running = false;
    s_wifi_pinned = false;
    s_port_open = false;
    s_setup_row = ROW_TARGET;
    s_target_count = 0u;
    s_target_sel = 0u;
    s_channel = 6u;
    s_cap_mode = CAP_MODE_PASSIVE;
    s_trigger_sel = TRIGGER_DURATION_DEFAULT;
    s_frames_seen = 0u;
    s_eapol_seen = 0u;
    s_tx_ok = 0u;
    s_tx_err = 0u;
    s_tx_warn = false;
    s_tx_warn_line[0] = '\0';
    s_record_ready = false;
    s_export_waiting = false;
    s_stop_reason = STOP_NONE;
    s_listen_until_us = 0u;
    s_last_ring_ts = 0u;
    eapol_handshake_init(&s_hs);

    akn_diag_log_memory("pmkid-open");
    s_wifi_started = akn_wifi_start() == AKN_OK;
    survey_refresh();
    if (s_target_count > 0u) {
        uint8_t ch = s_targets[0].channel;
        if (ch >= 1u && ch <= 14u) {
            s_channel = ch;
        }
    }
    AKN_LOGI("pmkid", "open aps=%u wifi=%s", (unsigned)s_target_count,
             s_wifi_started ? "scan" : "off");
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    if (s_running) {
        finish_run(STOP_USER);
    }
    if (s_trigger_active) {
        (void)trigger_ctrl_stop_user(&s_trigger, akn_hal_now_us());
        s_trigger_active = false;
    }
    capture_tick_stop();
    if (s_port_open) {
        akn_wifi_attack_close();
        s_port_open = false;
    }
    if (s_wifi_pinned) {
        akn_wifi_pin_channel(0u);
        s_wifi_pinned = false;
    }
    if (s_wifi_started) {
        akn_wifi_stop();
        s_wifi_started = false;
    }
    akn_diag_log_memory("pmkid-close");
    AKN_LOGI("pmkid", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_wifi_pmkid = {
    .id = "pmkid",
    .title = "WiFi: PMKID/Handshake",
    .category = "WiFi",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0,
};
