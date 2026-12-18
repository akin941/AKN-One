/*
 * app_wifi_beacon.c — Wi-Fi Beacon Spam / Probe Request Flood (TASKS.md
 * AKN-0007, ADR-0058, SECURITY_SCOPE §3.1/§3.5/§8). One setup screen selects
 * the mode (fixed-SSID beacon list, random-SSID beacons, wildcard probe
 * flood or fixed-SSID probe list), the bounded preset SSID list, the channel
 * (one channel, or hopping 1/6/11 or 1-13), the rate and the bounded
 * duration, then an explicit confirmation that names mode, channel, rate
 * and duration before anything is transmitted. The running screen shows the
 * active mode, current channel and hop, SSID class, rate/duration,
 * frames sent and elapsed/remaining time; BACK or OK stops immediately
 * (reason user) and closes the radio. The tick source runs only while
 * running and is cancelled on stop or app exit.
 *
 * The UI labels this honestly as frame-level spam, not continuous RF
 * jamming (SECURITY_SCOPE §3.5): valid 802.11 frames only.
 *
 * SSID names are preset on screen only and never logged; console logs carry
 * counts, mode/state labels and channel/rate/duration numbers.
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
#include "akn_wifi_attack_port.h"
#include "beacon_tick.h"
#include "flood_ctrl.h"
#include "gfx_font.h"
#include "ui_dialog.h"

#define HONEST_LINE1 "frame-level spam"
#define HONEST_LINE2 "not continuous RF jamming"
#define TX_FAIL_HINT "(radio mode/policy)"
#define BEACON_HOP_DWELL_MS 500u

typedef enum {
    MODE_SETUP = 0,
    MODE_RUNNING,
    MODE_STOPPED,
} app_mode_t;

typedef enum {
    ROW_MODE = 0,
    ROW_SSIDS,
    ROW_CHANNEL,
    ROW_RATE,
    ROW_DURATION,
    ROW_START,
    ROW_COUNT
} setup_row_t;

static const flood_mode_t k_modes[] = {
    FLOOD_MODE_BEACON_FIXED,     FLOOD_MODE_BEACON_RANDOM, FLOOD_MODE_PROBE_WILDCARD,
    FLOOD_MODE_PROBE_LIST,       FLOOD_MODE_BEACON_RSN_LOOK, FLOOD_MODE_BEACON_HIDDEN,
    FLOOD_MODE_BEACON_UTF8,      FLOOD_MODE_PROBE_MIX,
};

/* Bounded preset SSID table; the SSIDs row selects a prefix of 2, 4 or 6. */
static const char *const k_ssid_names[] = {
    "AKN-Lab", "AKN-Guest", "AKN-Test", "Free-WiFi", "CoffeeNet", "IoT-Dev",
};
static const uint8_t k_ssid_counts[] = {2u, 4u, 6u};
#define SSID_COUNT_DEFAULT 1u /* 4 preset SSIDs */

static const uint16_t k_rates_ms[] = {10u, 25u, 50u, 100u, 250u, 500u, 1000u};
#define RATE_DEFAULT 3u /* 100 ms */

static const uint16_t k_durations_s[] = {5u, 10u, 30u, 60u};
#define DURATION_DEFAULT 1u /* 10 s */

/* Channel options 0..13 are single channels 1..14; 14 hops 1/6/11 and 15
 * hops 1-13. */
#define CHANNEL_OPT_COUNT 16u
#define CHANNEL_SINGLE_COUNT 14u
#define CHANNEL_HOP_1611 14u
#define CHANNEL_HOP_1_13 15u
#define CHANNEL_DEFAULT 5u /* single channel 6 */

static akn_screen_t s_screen;
static app_mode_t s_mode;
static bool s_running;

static size_t s_setup_row;
static size_t s_mode_sel;
static size_t s_ssid_sel;
static size_t s_channel_sel;
static size_t s_rate_sel;
static size_t s_duration_sel;
static EXT_RAM_BSS_ATTR flood_cfg_t s_pending_cfg;
static EXT_RAM_BSS_ATTR flood_ctrl_t s_ctrl;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;
static bool s_tx_warn;
static char s_tx_warn_line[40];
static char s_val[24];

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
    AKN_LOGW("beacon", "TX failing: %s (radio mode/policy)", akn_err_str(err));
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

static void tenths_text(uint32_t ms, char *out, size_t n)
{
    (void)snprintf(out, n, "%lu.%lu", (unsigned long)(ms / 1000u),
                   (unsigned long)((ms % 1000u) / 100u));
}

static flood_mode_t mode_value(void)
{
    return k_modes[s_mode_sel];
}

static bool mode_is_list(void)
{
    flood_mode_t m = mode_value();
    return m == FLOOD_MODE_BEACON_FIXED || m == FLOOD_MODE_PROBE_LIST ||
           m == FLOOD_MODE_PROBE_MIX;
}

static bool mode_is_beacon(flood_mode_t m)
{
    return m == FLOOD_MODE_BEACON_FIXED || m == FLOOD_MODE_BEACON_RANDOM ||
           m == FLOOD_MODE_BEACON_RSN_LOOK || m == FLOOD_MODE_BEACON_HIDDEN ||
           m == FLOOD_MODE_BEACON_UTF8;
}

static const char *mode_label(void)
{
    switch (mode_value()) {
        case FLOOD_MODE_BEACON_FIXED:
            return "Beacon fixed";
        case FLOOD_MODE_BEACON_RANDOM:
            return "Beacon random";
        case FLOOD_MODE_PROBE_WILDCARD:
            return "Probe wildcard";
        case FLOOD_MODE_PROBE_LIST:
            return "Probe list";
        case FLOOD_MODE_BEACON_RSN_LOOK:
            return "Beacon RSN look";
        case FLOOD_MODE_BEACON_HIDDEN:
            return "Beacon hidden";
        case FLOOD_MODE_BEACON_UTF8:
            return "Beacon UTF8";
        case FLOOD_MODE_PROBE_MIX:
            return "Probe mix";
    }
    return "?";
}

static const char *mode_run_label(flood_mode_t m)
{
    switch (m) {
        case FLOOD_MODE_BEACON_FIXED:
            return "BEACON FIXED";
        case FLOOD_MODE_BEACON_RANDOM:
            return "BEACON RANDOM";
        case FLOOD_MODE_PROBE_WILDCARD:
            return "PROBE WILDCARD";
        case FLOOD_MODE_PROBE_LIST:
            return "PROBE LIST";
        case FLOOD_MODE_BEACON_RSN_LOOK:
            return "BEACON RSN LOOK";
        case FLOOD_MODE_BEACON_HIDDEN:
            return "BEACON HIDDEN";
        case FLOOD_MODE_BEACON_UTF8:
            return "BEACON UTF8";
        case FLOOD_MODE_PROBE_MIX:
            return "PROBE MIX";
    }
    return "?";
}

static void hop_text(const flood_cfg_t *cfg, char *out, size_t n)
{
    if (cfg->channel_count <= 1u) {
        (void)snprintf(out, n, "off");
        return;
    }
    if (cfg->channel_count == 3u) {
        (void)snprintf(out, n, "1,6,11");
        return;
    }
    (void)snprintf(out, n, "1-13");
}

static void channel_text(const flood_cfg_t *cfg, char *out, size_t n)
{
    if (cfg->channel_count <= 1u) {
        (void)snprintf(out, n, "ch %u", (unsigned)cfg->channels[0]);
        return;
    }
    char hop[16];
    hop_text(cfg, hop, sizeof hop);
    (void)snprintf(out, n, "hop %s", hop);
}

static void ssid_class_text(const flood_cfg_t *cfg, char *out, size_t n)
{
    switch (cfg->mode) {
        case FLOOD_MODE_BEACON_FIXED:
            (void)snprintf(out, n, "SSID fixed x%u", (unsigned)cfg->ssid_count);
            return;
        case FLOOD_MODE_BEACON_RANDOM:
            (void)snprintf(out, n, "SSID random");
            return;
        case FLOOD_MODE_PROBE_WILDCARD:
            (void)snprintf(out, n, "SSID wildcard");
            return;
        case FLOOD_MODE_PROBE_LIST:
            (void)snprintf(out, n, "SSID list x%u", (unsigned)cfg->ssid_count);
            return;
        case FLOOD_MODE_BEACON_RSN_LOOK:
            (void)snprintf(out, n, "SSID RSN look");
            return;
        case FLOOD_MODE_BEACON_HIDDEN:
            (void)snprintf(out, n, "SSID hidden");
            return;
        case FLOOD_MODE_BEACON_UTF8:
            (void)snprintf(out, n, "SSID UTF8 x2");
            return;
        case FLOOD_MODE_PROBE_MIX:
            (void)snprintf(out, n, "SSID mix x%u", (unsigned)cfg->ssid_count);
            return;
    }
    (void)snprintf(out, n, "?");
}

/* ---- setup ------------------------------------------------------------------------------- */

static const char *setup_value(size_t row)
{
    switch (row) {
        case ROW_MODE:
            return mode_label();
        case ROW_SSIDS:
            if (!mode_is_list()) {
                return "-";
            }
            (void)snprintf(s_val, sizeof s_val, "%u fixed",
                           (unsigned)k_ssid_counts[s_ssid_sel]);
            return s_val;
        case ROW_CHANNEL:
            if (s_channel_sel < CHANNEL_SINGLE_COUNT) {
                (void)snprintf(s_val, sizeof s_val, "ch %u",
                               (unsigned)(s_channel_sel + 1u));
            } else if (s_channel_sel == CHANNEL_HOP_1611) {
                (void)snprintf(s_val, sizeof s_val, "hop 1,6,11");
            } else {
                (void)snprintf(s_val, sizeof s_val, "hop 1-13");
            }
            return s_val;
        case ROW_RATE:
            (void)snprintf(s_val, sizeof s_val, "%ums", (unsigned)k_rates_ms[s_rate_sel]);
            return s_val;
        case ROW_DURATION:
            (void)snprintf(s_val, sizeof s_val, "%us", (unsigned)k_durations_s[s_duration_sel]);
            return s_val;
        case ROW_START:
            return "OK";
        case ROW_COUNT:
            break;
    }
    return "";
}

static void setup_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    static const char *const k_labels[ROW_COUNT] = {"Mode",   "SSIDs",  "Channel",
                                                    "Rate",   "Duration", "Start flood"};
    int16_t w = c.w;
    for (size_t i = 0; i < ROW_COUNT; i++) {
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
    int16_t y2 = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    int16_t y1 = (int16_t)(y2 - 12);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y1, HONEST_LINE1, AKN_THEME_FG,
                   AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y2, HONEST_LINE2, AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static bool row_adjust(size_t row, int dir)
{
    switch (row) {
        case ROW_MODE: {
            size_t n = sizeof k_modes / sizeof k_modes[0];
            s_mode_sel = dir > 0 ? (s_mode_sel + 1u) % n : (s_mode_sel + n - 1u) % n;
            AKN_LOGI("beacon", "mode %s", mode_label());
            return true;
        }
        case ROW_SSIDS: {
            if (!mode_is_list()) {
                return false;
            }
            size_t n = sizeof k_ssid_counts / sizeof k_ssid_counts[0];
            s_ssid_sel = dir > 0 ? (s_ssid_sel + 1u) % n : (s_ssid_sel + n - 1u) % n;
            AKN_LOGI("beacon", "ssid count %u", (unsigned)k_ssid_counts[s_ssid_sel]);
            return true;
        }
        case ROW_CHANNEL:
            if (dir > 0) {
                s_channel_sel = (s_channel_sel + 1u) % CHANNEL_OPT_COUNT;
            } else {
                s_channel_sel = (s_channel_sel + CHANNEL_OPT_COUNT - 1u) % CHANNEL_OPT_COUNT;
            }
            if (s_channel_sel < CHANNEL_SINGLE_COUNT) {
                AKN_LOGI("beacon", "channel %u", (unsigned)(s_channel_sel + 1u));
            } else if (s_channel_sel == CHANNEL_HOP_1611) {
                AKN_LOGI("beacon", "channel hop 1,6,11");
            } else {
                AKN_LOGI("beacon", "channel hop 1-13");
            }
            return true;
        case ROW_RATE: {
            size_t n = sizeof k_rates_ms / sizeof k_rates_ms[0];
            s_rate_sel = dir > 0 ? (s_rate_sel + 1u) % n : (s_rate_sel + n - 1u) % n;
            AKN_LOGI("beacon", "rate %u", (unsigned)k_rates_ms[s_rate_sel]);
            return true;
        }
        case ROW_DURATION: {
            size_t n = sizeof k_durations_s / sizeof k_durations_s[0];
            s_duration_sel =
                dir > 0 ? (s_duration_sel + 1u) % n : (s_duration_sel + n - 1u) % n;
            AKN_LOGI("beacon", "duration %u", (unsigned)k_durations_s[s_duration_sel]);
            return true;
        }
        case ROW_START:
        case ROW_COUNT:
            return false;
    }
    return false;
}

/* Build the configuration the setup screen currently shows. */
static void build_cfg(flood_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = mode_value();
    if (mode_is_list()) {
        uint8_t count = k_ssid_counts[s_ssid_sel];
        size_t available = sizeof k_ssid_names / sizeof k_ssid_names[0];
        if (count > available) {
            count = (uint8_t)available;
        }
        cfg->ssid_count = count;
        for (uint8_t i = 0; i < count; i++) {
            size_t len = strlen(k_ssid_names[i]);
            if (len > FLOOD_SSID_MAX) {
                len = FLOOD_SSID_MAX;
            }
            cfg->ssids[i].len = (uint8_t)len;
            memcpy(cfg->ssids[i].data, k_ssid_names[i], len);
        }
    }
    if (s_channel_sel < CHANNEL_SINGLE_COUNT) {
        cfg->channel_count = 1u;
        cfg->channels[0] = (uint8_t)(s_channel_sel + 1u);
    } else if (s_channel_sel == CHANNEL_HOP_1611) {
        cfg->channel_count = 3u;
        cfg->channels[0] = 1u;
        cfg->channels[1] = 6u;
        cfg->channels[2] = 11u;
    } else {
        cfg->channel_count = 13u;
        for (uint8_t i = 0; i < 13u; i++) {
            cfg->channels[i] = (uint8_t)(i + 1u);
        }
    }
    cfg->channel_dwell_ms = (uint16_t)BEACON_HOP_DWELL_MS;
    cfg->interval_ms = k_rates_ms[s_rate_sel];
    cfg->duration_ms = (uint32_t)k_durations_s[s_duration_sel] * 1000u;
    cfg->seed = 0u; /* controller default seed */
}

/* ---- run control ------------------------------------------------------------------------- */

static akn_err_t app_tx(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    return akn_wifi_attack_tx(frame, len);
}

static akn_err_t app_channel(void *ctx, uint8_t channel)
{
    (void)ctx;
    akn_err_t err = akn_wifi_attack_set_channel(channel);
    if (err == AKN_OK) {
        AKN_LOGI("beacon", "channel %u", (unsigned)channel);
    }
    return err;
}

static void finish_run(void)
{
    refresh_tx_stats();
    beacon_tick_stop();
    akn_wifi_attack_close();
    s_running = false;
    s_mode = MODE_STOPPED;
    AKN_LOGI("beacon", "stop reason=%s sent=%lu elapsed=%lu remaining=%lu",
             flood_stop_reason_str(s_ctrl.stop_reason), (unsigned long)s_ctrl.frames_sent,
             (unsigned long)s_ctrl.elapsed_ms, (unsigned long)s_ctrl.remaining_ms);
    invalidate_all();
}

static void stop_user(void)
{
    if (!s_running) {
        return;
    }
    (void)flood_ctrl_stop_user(&s_ctrl, akn_hal_now_us());
    finish_run();
}

static void start_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("beacon", "start cancelled");
        return;
    }
    s_tx_ok = 0u;
    s_tx_err = 0u;
    s_tx_warn = false;
    s_tx_warn_line[0] = '\0';
    akn_err_t err = akn_wifi_attack_open(s_pending_cfg.channels[0]);
    if (err != AKN_OK) {
        AKN_LOGW("beacon", "radio open failed: %s", akn_err_str(err));
        alert_error("Radio error", "radio error", err);
        return;
    }
    refresh_tx_stats();
    flood_ctrl_init(&s_ctrl);
    err = flood_ctrl_confirm(&s_ctrl, &s_pending_cfg);
    if (err != AKN_OK) {
        akn_wifi_attack_close();
        AKN_LOGW("beacon", "setup refused: %s", akn_err_str(err));
        alert_error("Invalid setup", "setup error", err);
        return;
    }
    err = flood_ctrl_start(&s_ctrl, akn_hal_now_us());
    if (err != AKN_OK) {
        akn_wifi_attack_close();
        AKN_LOGW("beacon", "start failed: %s", akn_err_str(err));
        alert_error("Start error", "start error", err);
        return;
    }
    err = beacon_tick_start();
    if (err != AKN_OK) {
        (void)flood_ctrl_stop_user(&s_ctrl, akn_hal_now_us());
        akn_wifi_attack_close();
        AKN_LOGW("beacon", "timer failed: %s", akn_err_str(err));
        alert_error("Timer error", "timer error", err);
        return;
    }
    s_running = true;
    s_mode = MODE_RUNNING;
    char channel[24];
    channel_text(&s_pending_cfg, channel, sizeof channel);
    AKN_LOGI("beacon", "start mode=%s ch=%s rate=%u duration=%u ssids=%u",
             flood_mode_str(s_pending_cfg.mode), channel,
             (unsigned)s_pending_cfg.interval_ms, (unsigned)s_pending_cfg.duration_ms,
             (unsigned)s_pending_cfg.ssid_count);
    invalidate_all();
}

static void ask_start(void)
{
    flood_cfg_t cfg;
    build_cfg(&cfg);
    flood_ctrl_t tmp;
    flood_ctrl_init(&tmp);
    akn_err_t err = flood_ctrl_confirm(&tmp, &cfg);
    if (err != AKN_OK) {
        AKN_LOGW("beacon", "confirm refused: %s", akn_err_str(err));
        alert("Invalid setup", "Check the mode and parameters.");
        return;
    }
    s_pending_cfg = cfg;

    bool beacon = mode_is_beacon(cfg.mode);
    char title[32];
    (void)snprintf(title, sizeof title, "Start %s?", beacon ? "beacon" : "probe");

    char line_mode[32];
    switch (cfg.mode) {
        case FLOOD_MODE_BEACON_FIXED:
            (void)snprintf(line_mode, sizeof line_mode, "Beacon fixed SSID x%u",
                           (unsigned)cfg.ssid_count);
            break;
        case FLOOD_MODE_BEACON_RANDOM:
            (void)snprintf(line_mode, sizeof line_mode, "Beacon random SSID");
            break;
        case FLOOD_MODE_PROBE_WILDCARD:
            (void)snprintf(line_mode, sizeof line_mode, "Probe wildcard SSID");
            break;
        case FLOOD_MODE_PROBE_LIST:
            (void)snprintf(line_mode, sizeof line_mode, "Probe SSID list x%u",
                           (unsigned)cfg.ssid_count);
            break;
        case FLOOD_MODE_BEACON_RSN_LOOK:
            (void)snprintf(line_mode, sizeof line_mode, "Beacon RSN look");
            break;
        case FLOOD_MODE_BEACON_HIDDEN:
            (void)snprintf(line_mode, sizeof line_mode, "Beacon hidden SSID");
            break;
        case FLOOD_MODE_BEACON_UTF8:
            (void)snprintf(line_mode, sizeof line_mode, "Beacon UTF8 SSID x2");
            break;
        case FLOOD_MODE_PROBE_MIX:
            (void)snprintf(line_mode, sizeof line_mode, "Probe mix x%u",
                           (unsigned)cfg.ssid_count);
            break;
    }
    char line_ch[32];
    if (cfg.channel_count <= 1u) {
        (void)snprintf(line_ch, sizeof line_ch, "ch=%u", (unsigned)cfg.channels[0]);
    } else {
        char hop[16];
        hop_text(&cfg, hop, sizeof hop);
        (void)snprintf(line_ch, sizeof line_ch, "ch=%s", hop);
    }
    const char *h1 = cfg.mode == FLOOD_MODE_BEACON_RSN_LOOK ? "RSN IE look only" : HONEST_LINE1;
    const char *h2 = cfg.mode == FLOOD_MODE_BEACON_RSN_LOOK ? "open/no encryption" : HONEST_LINE2;
    char msg[160];
    (void)snprintf(msg, sizeof msg, "%s\n%s\nrate=%ums dur=%us\n%s\n%s", line_mode, line_ch,
                   (unsigned)cfg.interval_ms, (unsigned)(cfg.duration_ms / 1000u), h1, h2);
    AKN_LOGI("beacon", "confirm mode=%s ch=%s rate=%u duration=%u ssids=%u",
             flood_mode_str(cfg.mode), line_ch, (unsigned)cfg.interval_ms,
             (unsigned)cfg.duration_ms, (unsigned)cfg.ssid_count);
    (void)akn_ui_dialog_confirm(title, msg, start_confirmed, NULL);
}

static void step_flood(void)
{
    akn_err_t err = flood_ctrl_tick(&s_ctrl, akn_hal_now_us(), app_tx, app_channel, NULL);
    refresh_tx_stats();
    if (s_ctrl.state == FLOOD_STATE_STOPPED) {
        if (err != AKN_OK) {
            AKN_LOGW("beacon", "flood failed: %s", akn_err_str(err));
            if (s_ctrl.tx_errors > 0u) {
                note_tx_failure(err);
            }
        }
        finish_run();
        return;
    }
    if (err != AKN_OK) {
        AKN_LOGW("beacon", "tick failed: %s", akn_err_str(err));
        if (s_ctrl.tx_errors > 0u) {
            note_tx_failure(err);
        }
    }
    invalidate_all();
}

/* ---- running / stopped screens ----------------------------------------------------------- */

static void draw_run_line(gfx_surface_t *s, int16_t x, int16_t y, int16_t cols, const char *text,
                          uint16_t fg)
{
    char line[96];
    (void)snprintf(line, sizeof line, "%s", text);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, fg, AKN_THEME_BG, true);
}

static void draw_honest_footer(gfx_surface_t *s, gfx_rect_t c)
{
    int16_t y2 = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    int16_t y1 = (int16_t)(y2 - 12);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y1, HONEST_LINE1, AKN_THEME_FG,
                   AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y2, HONEST_LINE2, AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static void running_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char hop[16];
    char ssid_line[24];
    char el[16];
    char rem[16];

    (void)snprintf(line, sizeof line, "MODE %s", mode_run_label(s_pending_cfg.mode));
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    hop_text(&s_pending_cfg, hop, sizeof hop);
    uint8_t ch = s_ctrl.current_channel != 0u ? s_ctrl.current_channel
                                              : s_pending_cfg.channels[0];
    (void)snprintf(line, sizeof line, "CH %u hop=%s", (unsigned)ch, hop);
    draw_run_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    ssid_class_text(&s_pending_cfg, ssid_line, sizeof ssid_line);
    draw_run_line(s, x, y, cols, ssid_line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "rate=%ums dur=%us", (unsigned)s_pending_cfg.interval_ms,
                   (unsigned)(s_pending_cfg.duration_ms / 1000u));
    draw_run_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    tenths_text(s_ctrl.elapsed_ms, el, sizeof el);
    tenths_text(s_ctrl.remaining_ms, rem, sizeof rem);
    (void)snprintf(line, sizeof line, "sent %lu elapsed=%ss rem=%ss",
                   (unsigned long)s_ctrl.frames_sent, el, rem);
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "TX ok: %lu  err: %lu", (unsigned long)s_tx_ok,
                   (unsigned long)s_tx_err);
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    if (s_tx_warn) {
        draw_run_line(s, x, y, cols, s_tx_warn_line, AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
        draw_run_line(s, x, y, cols, TX_FAIL_HINT, AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
    }
    draw_run_line(s, x, y, cols, "BACK stops now", AKN_THEME_FG);

    draw_honest_footer(s, c);
}

static void stopped_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char hop[16];
    char ssid_line[24];
    char el[16];
    char rem[16];

    (void)snprintf(line, sizeof line, "MODE %s", mode_run_label(s_pending_cfg.mode));
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "STOPPED: %s", flood_stop_reason_str(s_ctrl.stop_reason));
    draw_run_line(s, x, y, cols, line,
                  s_ctrl.stop_reason == FLOOD_STOP_ERROR ? AKN_THEME_ERROR : AKN_THEME_FG);
    y = (int16_t)(y + 12);
    hop_text(&s_pending_cfg, hop, sizeof hop);
    uint8_t ch = s_ctrl.current_channel != 0u ? s_ctrl.current_channel
                                              : s_pending_cfg.channels[0];
    (void)snprintf(line, sizeof line, "CH %u hop=%s", (unsigned)ch, hop);
    draw_run_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    ssid_class_text(&s_pending_cfg, ssid_line, sizeof ssid_line);
    draw_run_line(s, x, y, cols, ssid_line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    tenths_text(s_ctrl.elapsed_ms, el, sizeof el);
    tenths_text(s_ctrl.remaining_ms, rem, sizeof rem);
    (void)snprintf(line, sizeof line, "sent %lu elapsed=%ss rem=%ss",
                   (unsigned long)s_ctrl.frames_sent, el, rem);
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "TX ok: %lu  err: %lu", (unsigned long)s_tx_ok,
                   (unsigned long)s_tx_err);
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "rate=%ums dur=%us", (unsigned)s_pending_cfg.interval_ms,
                   (unsigned)(s_pending_cfg.duration_ms / 1000u));
    draw_run_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_run_line(s, x, y, cols, "OK/BACK: setup", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    if (s_tx_warn) {
        draw_run_line(s, x, y, cols, s_tx_warn_line, AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
        draw_run_line(s, x, y, cols, TX_FAIL_HINT, AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
    }

    draw_honest_footer(s, c);
}

/* ---- events ------------------------------------------------------------------------------ */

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

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        if (s_mode == MODE_RUNNING) {
            step_flood();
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
            stop_user();
        }
        return true; /* every key is the run's while transmitting */
    }
    if (s_mode == MODE_STOPPED) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            s_mode = MODE_SETUP;
            invalidate_all();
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
    memset(&s_ctrl, 0, sizeof s_ctrl);
    memset(&s_pending_cfg, 0, sizeof s_pending_cfg);
    s_screen = (akn_screen_t){
        .name = "WiFi Beacon",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    s_mode = MODE_SETUP;
    s_running = false;
    s_setup_row = 0u;
    s_mode_sel = 0u;
    s_ssid_sel = SSID_COUNT_DEFAULT;
    s_channel_sel = CHANNEL_DEFAULT;
    s_rate_sel = RATE_DEFAULT;
    s_duration_sel = DURATION_DEFAULT;
    s_tx_ok = 0u;
    s_tx_err = 0u;
    s_tx_warn = false;
    s_tx_warn_line[0] = '\0';

    akn_diag_log_memory("beacon-open");
    AKN_LOGI("beacon", "open mode=%s", mode_label());
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    if (s_running) {
        (void)flood_ctrl_stop_user(&s_ctrl, akn_hal_now_us());
        beacon_tick_stop();
        akn_wifi_attack_close();
        s_running = false;
        AKN_LOGI("beacon", "stop reason=%s sent=%lu elapsed=%lu remaining=%lu",
                 flood_stop_reason_str(s_ctrl.stop_reason), (unsigned long)s_ctrl.frames_sent,
                 (unsigned long)s_ctrl.elapsed_ms, (unsigned long)s_ctrl.remaining_ms);
    }
    beacon_tick_stop();
    akn_diag_log_memory("beacon-close");
    AKN_LOGI("beacon", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_wifi_beacon = {
    .id = "beacon",
    .title = "WiFi: Beacon/Probe",
    .category = "WiFi",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0, /* always available on the ESP32-S3 (ADR-0030) */
};
