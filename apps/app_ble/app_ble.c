/*
 * app_ble.c — BLE Scanner + Advertising Spam (TASKS.md AKN-0011, ADR-0061,
 * SECURITY_SCOPE §3.3/§8) and GATT Explorer (TASKS.md AKN-0012, ADR-0062).
 * Flow: the app opens the passive BLE scan and shows a live device list
 * (name, address, address type, RSSI, last seen); OK opens a detail screen
 * with the parsed advertisement fields (flags, 16/128-bit UUID lists,
 * manufacturer and service data, iBeacon/Eddystone detection). From detail
 * OK starts the GATT explorer: an explicit connect confirmation naming the
 * target, scan stop/release, service/characteristic discovery with UUIDs and
 * properties, optional explicitly confirmed read with logged result, and a
 * clean BACK/timeout disconnect; the scanner resumes after disconnect.
 * The last list row opens the spam setup: mode (adv flood, UUID spam, name
 * spoof, iBeacon, Eddystone), preset, interval, duration and burst, all
 * bounded by the AKN-0010 policy. Starting stops the passive scan first,
 * confirms explicitly with the single-radio note ("TX while scanning is not
 * possible"), and runs through the pure controller. The running screen shows
 * mode, rate/burst, advertisements sent and elapsed/remaining time; BACK/OK
 * stops at once, releases advertising and resumes the passive scan. Leaving
 * the app stops TX/GATT and the scan. Nothing starts at boot.
 *
 * Addresses, names and payload bytes are drawn on the screen only; console
 * logs carry counts, indices, handles, mode/rate numbers and state/reason
 * labels (plus the explicit GATT read result), never device identity.
 */
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_ble.h"
#include "akn_ble_attack_port.h"
#include "akn_ble_gatt.h"
#include "akn_ble_gatt_port.h"
#include "akn_buzzer.h"
#include "akn_diag.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ble_adv.h"
#include "ble_spam_ctrl.h"
#include "ble_svc.h"
#include "conn_flood_ctrl.h"
#include "ble_tick.h"
#include "gfx_font.h"
#include "ui_dialog.h"

#define LIST_ROW_H 30
#define LIST_TEXT_LINES 3
#define DETAIL_COLS_240 37
#define DETAIL_UUID128_SHOWN 13u

typedef enum {
    MODE_SCAN = 0,
    MODE_DETAIL,
    MODE_SPAM_SETUP,
    MODE_RUNNING,
    MODE_STOPPED,
    MODE_GATT_CONNECTING,
    MODE_GATT_DISCOVERING,
    MODE_GATT_SERVICES,
    MODE_GATT_CHARS,
    MODE_GATT_CHAR,
    MODE_GATT_DISCONNECTED,
    MODE_CONN_SETUP,
    MODE_CONN_RUNNING,
    MODE_CONN_STOPPED,
} app_mode_t;

typedef enum {
    CONN_ROW_INTERVAL = 0,
    CONN_ROW_TIMEOUT,
    CONN_ROW_DURATION,
    CONN_ROW_ATTEMPTS,
    CONN_ROW_START,
    CONN_ROW_COUNT
} conn_setup_row_t;

typedef enum {
    ROW_MODE = 0,
    ROW_PRESET,
    ROW_INTERVAL,
    ROW_DURATION,
    ROW_BURST,
    ROW_START,
    ROW_COUNT
} setup_row_t;

static const ble_spam_mode_t k_modes[] = {
    BLE_SPAM_MODE_ADV_FLOOD, BLE_SPAM_MODE_UUID_SPAM, BLE_SPAM_MODE_NAME_SPOOF,
    BLE_SPAM_MODE_IBEACON,   BLE_SPAM_MODE_EDDYSTONE,
};
#define SPAM_MODE_CHOICES (sizeof k_modes / sizeof k_modes[0])
static const char *const k_mode_labels[] = {"adv flood", "uuid spam", "name spoof", "ibeacon",
                                            "eddystone"};
static const char *const k_mode_upper[] = {"ADV FLOOD", "UUID SPAM", "NAME SPOOF", "IBEACON",
                                           "EDDYSTONE"};
static const uint16_t k_intervals_ms[] = {100u, 250u, 500u, 1000u};
static const uint32_t k_durations_s[] = {5u, 10u, 30u, 60u};
static const uint8_t k_bursts[] = {8u, 16u, 32u};
#define INTERVAL_DEFAULT 1u /* 250 ms */
#define DURATION_DEFAULT 0u /* 5 s */
#define BURST_DEFAULT 2u    /* 32 */

static akn_screen_t s_screen;
static app_mode_t s_mode;
static bool s_running;
static bool s_ble_started;

/* Device-list snapshot and detail copy (PSRAM, linker.lf). */
static ble_svc_t s_ble;
static ble_device_t s_detail;
static size_t s_list_sel;
static size_t s_list_top;
static size_t s_detail_index;

/* GATT explorer state (AKN-0012). */
static ble_device_t s_gatt_target;
static akn_gatt_ctrl_t s_gatt;
static akn_gatt_model_t s_gatt_model;
static uint16_t s_gatt_svc_sel;
static uint16_t s_gatt_svc_top;
static uint16_t s_gatt_svc_index;
static uint16_t s_gatt_chr_sel;
static uint16_t s_gatt_chr_top;
static bool s_gatt_active;
static bool s_gatt_read_waiting;
static bool s_gatt_read_done;
static bool s_gatt_read_ok;
static uint16_t s_gatt_read_handle;
static uint8_t s_gatt_read_len;
static uint8_t s_gatt_read_data[AKN_GATT_VALUE_MAX];
static uint32_t s_gatt_read_seq_seen;

/* Setup state. */
static size_t s_mode_sel;
static size_t s_preset_sel;
static size_t s_interval_sel;
static size_t s_duration_sel;
static size_t s_burst_sel;
static size_t s_setup_row;
static char s_val[40];

/* Run state. */
static ble_spam_cfg_t s_pending_cfg;
static ble_spam_ctrl_t s_ctrl;

/* Connection flood state (AKN-0024, ADR-0073). */
static const uint16_t k_conn_intervals_ms[] = {500u, 1000u, 2000u, 3000u};
static const uint16_t k_conn_timeouts_ms[] = {1000u, 2000u, 3000u, 5000u};
static const uint32_t k_conn_durations_s[] = {5u, 10u, 30u, 60u};
static const uint8_t k_conn_attempts[] = {5u, 10u, 20u, 60u};
#define CONN_INTERVAL_DEFAULT 1u /* 1000 ms */
#define CONN_TIMEOUT_DEFAULT  1u /* 2000 ms */
#define CONN_DURATION_DEFAULT 0u /* 5 s */
#define CONN_ATTEMPTS_DEFAULT 1u /* 10 */
static ble_device_t s_conn_target;
static size_t s_conn_row;
static size_t s_conn_interval_sel;
static size_t s_conn_timeout_sel;
static size_t s_conn_duration_sel;
static size_t s_conn_attempts_sel;
static conn_flood_request_t s_conn_pending;
static conn_flood_ctrl_t s_conn;
static bool s_conn_running;
static uint32_t s_conn_seq_seen;

/* ---- helpers ----------------------------------------------------------------------------- */

static void alert(const char *title, const char *text)
{
    (void)akn_ui_dialog_alert(title, text, NULL, NULL);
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

static int16_t text_cols(gfx_rect_t c, bool overflow)
{
    int16_t w = (int16_t)(c.w - 2 * AKN_THEME_TEXT_X - (overflow ? AKN_THEME_SCROLLBAR_W : 0));
    return (int16_t)(w / gfx_font_mono10.w);
}

static const char *addr_type_label(uint8_t type)
{
    if (type == 0u) {
        return "public";
    }
    if (type == 1u) {
        return "random";
    }
    (void)snprintf(s_val, sizeof s_val, "type%u", (unsigned)type);
    return s_val;
}

static size_t list_device_count(void)
{
    return s_ble.count < BLE_SVC_MAX_DEVICES ? s_ble.count : BLE_SVC_MAX_DEVICES;
}

static size_t list_entry_count(void)
{
    return list_device_count() + 1u; /* devices plus the spam row */
}

static uint32_t age_s(uint32_t last_seen_ms, uint32_t now_ms)
{
    if (now_ms < last_seen_ms) {
        return 0u;
    }
    return (now_ms - last_seen_ms) / 1000u;
}

static void devices_refresh(void)
{
    akn_ble_devices_copy(&s_ble);
    size_t entries = list_entry_count();
    if (s_list_sel >= entries) {
        s_list_sel = entries - 1u;
    }
    size_t rows = (size_t)(akn_ui_content_rect().h / LIST_ROW_H);
    if (s_list_top + rows > entries) {
        s_list_top = entries > rows ? entries - rows : 0u;
    }
}

/* ---- scanner list ------------------------------------------------------------------------ */

static void list_select(size_t want)
{
    size_t total = list_entry_count();
    if (want >= total) {
        want = total - 1u;
    }
    s_list_sel = want;
    size_t rows = (size_t)(akn_ui_content_rect().h / LIST_ROW_H);
    if (s_list_sel < s_list_top) {
        s_list_top = s_list_sel;
    } else if (s_list_sel >= s_list_top + rows) {
        s_list_top = s_list_sel + 1u - rows;
    }
    AKN_LOGI("ble", "list sel=%u kind=%s", (unsigned)s_list_sel,
             s_list_sel < list_device_count() ? "device" : "spam");
    akn_buzzer_click();
    invalidate_all();
}

static void list_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    size_t total = list_entry_count();
    size_t rows = (size_t)(c.h / LIST_ROW_H);
    bool overflow = total > rows;
    int16_t cols = text_cols(c, overflow);
    for (size_t i = 0; i < rows && s_list_top + i < total; i++) {
        size_t idx = s_list_top + i;
        bool selected = idx == s_list_sel;
        uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        int16_t y = (int16_t)(c.y + (int16_t)i * LIST_ROW_H);
        if (selected) {
            gfx_fill(
                s, (gfx_rect_t){c.x, y,
                                (int16_t)(c.w - (overflow ? AKN_THEME_SCROLLBAR_W : 0)),
                                LIST_ROW_H},
                bg);
        }
        int16_t tx = (int16_t)(c.x + AKN_THEME_TEXT_X);
        char line[96];
        if (idx < list_device_count()) {
            const ble_device_t *d = &s_ble.dev[idx];
            char name[BLE_SVC_NAME_MAX + 1u];
            char addr[BLE_SVC_ADDR_STR];
            ble_svc_name_str(d, name, sizeof name);
            ble_svc_addr_str(d->addr, addr, sizeof addr);
            (void)snprintf(line, sizeof line, "%s rssi=%d", name, d->rssi_last);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, tx, y, line, fg, bg, true);
            (void)snprintf(line, sizeof line, "%s type=%s", addr, addr_type_label(d->addr_type));
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 10), line, fg, bg, true);
            uint32_t now_ms = (uint32_t)(akn_hal_now_us() / 1000u);
            (void)snprintf(line, sizeof line, "last=%lus seen=%lu",
                           (unsigned long)age_s(d->last_seen_ms, now_ms),
                           (unsigned long)d->seen_count);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 20), line, fg, bg, true);
        } else {
            (void)gfx_text(s, &gfx_font_mono10, tx, y, "Advertising spam",
                           selected ? fg : AKN_THEME_ACCENT, bg, true);
            (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 10), "Open mode/rate setup", fg, bg,
                           true);
            (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 20), "OK: spam setup", fg, bg,
                           true);
        }
    }
    if (overflow) {
        gfx_rect_t track = {(int16_t)(c.x + c.w - AKN_THEME_SCROLLBAR_W), c.y, AKN_THEME_SCROLLBAR_W,
                            c.h};
        gfx_fill(s, track, AKN_THEME_SCROLL_BAR);
        int32_t thumb_h = (int32_t)c.h * (int32_t)rows / (int32_t)total;
        int32_t thumb_y = (int32_t)c.h * (int32_t)s_list_top / (int32_t)total;
        gfx_fill(s,
                 (gfx_rect_t){track.x, (int16_t)(c.y + thumb_y), AKN_THEME_SCROLLBAR_W,
                              (int16_t)(thumb_h < 4 ? 4 : thumb_h)},
                 AKN_THEME_SCROLL_THUMB);
    }
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X,
                   (int16_t)(c.y + c.h - gfx_font_mono10.h - 2),
                   s_ble_started ? "scan: passive" : "scan: off", AKN_THEME_FG, AKN_THEME_BG,
                   true);
}

/* ---- device detail ----------------------------------------------------------------------- */

static void format_uuid16(char *out, size_t n, const uint8_t *v, uint8_t len)
{
    size_t o = 0u;
    for (size_t i = 0u; i + 1u < len && o + 1u < n; i += 2u) {
        uint16_t u = (uint16_t)(v[i] | ((uint16_t)v[i + 1u] << 8));
        o += (size_t)snprintf(out + o, n - o, "%s%04x", o == 0u ? "" : " ", (unsigned)u);
    }
    if (o == 0u && n > 0u) {
        (void)snprintf(out, n, "-");
    }
}

static void format_uuid128(char *out, size_t n, const uint8_t *v, uint8_t len)
{
    static const char k_hex[] = "0123456789abcdef";
    if (len < 16u) {
        (void)snprintf(out, n, "-");
        return;
    }
    size_t show = len;
    if (show > DETAIL_UUID128_SHOWN) {
        show = DETAIL_UUID128_SHOWN;
    }
    size_t o = 0u;
    for (size_t i = 0u; i < show && o + 2u < n; i++) {
        out[o++] = k_hex[(v[i] >> 4) & 0x0Fu];
        out[o++] = k_hex[v[i] & 0x0Fu];
    }
    if (len > DETAIL_UUID128_SHOWN && o + 2u < n) {
        out[o++] = '.';
        out[o++] = '.';
    }
    out[o] = '\0';
}

#define DETAIL_HEX_PREVIEW_BYTES 8u

static void format_hex_tail(char *out, size_t n, const uint8_t *v, uint8_t len, size_t from)
{
    static const char k_hex[] = "0123456789abcdef";
    size_t o = 0u;
    out[0] = '\0';
    size_t count = len > from ? (size_t)len - from : 0u;
    size_t show = count > DETAIL_HEX_PREVIEW_BYTES ? DETAIL_HEX_PREVIEW_BYTES : count;
    for (size_t i = 0u; i < show && o + 2u < n; i++) {
        uint8_t byte = v[from + i];
        out[o++] = k_hex[(byte >> 4) & 0x0Fu];
        out[o++] = k_hex[byte & 0x0Fu];
    }
    if (count > show && o + 2u < n) {
        out[o++] = '.';
        out[o++] = '.';
    }
    if (o == 0u) {
        (void)snprintf(out, n, "-");
    } else {
        out[o] = '\0';
    }
}

static void detail_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t cols = text_cols(c, false);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);

    ble_adv_t adv;
    memset(&adv, 0, sizeof adv);
    if (s_detail.ad_len > 0u) {
        (void)ble_adv_parse_ad(s_detail.ad, s_detail.ad_len, &adv);
    }
    char line[96];
    char addr[BLE_SVC_ADDR_STR];
    char name[BLE_SVC_NAME_MAX + 1u];
    char uuid[40];
    ble_svc_addr_str(s_detail.addr, addr, sizeof addr);
    ble_svc_name_str(&s_detail, name, sizeof name);

    (void)snprintf(line, sizeof line, "ADDR %s", addr);
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "TYPE %s  RSSI %d", addr_type_label(s_detail.addr_type),
                   s_detail.rssi_last);
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "NAME %s", name);
    fit_ascii(line, cols);
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    uint32_t now_ms = (uint32_t)(akn_hal_now_us() / 1000u);
    (void)snprintf(line, sizeof line, "LAST %lus ago seen=%lu",
                   (unsigned long)age_s(s_detail.last_seen_ms, now_ms),
                   (unsigned long)s_detail.seen_count);
    fit_ascii(line, cols);
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);

    if (adv.has_flags) {
        (void)snprintf(line, sizeof line, "FLAGS 0x%02x", (unsigned)adv.flags);
    } else {
        (void)snprintf(line, sizeof line, "FLAGS -");
    }
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);

    format_uuid16(uuid, sizeof uuid, adv.uuid16, adv.uuid16_len);
    (void)snprintf(line, sizeof line, "UUID16 %s", uuid);
    fit_ascii(line, cols);
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);

    format_uuid128(uuid, sizeof uuid, adv.uuid128, adv.uuid128_len);
    (void)snprintf(line, sizeof line, "UUID128 %s", uuid);
    fit_ascii(line, cols);
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);

    if (adv.mfg_len >= 2u) {
        uint16_t company = (uint16_t)(adv.mfg[0] | ((uint16_t)adv.mfg[1] << 8));
        format_hex_tail(uuid, sizeof uuid, adv.mfg, adv.mfg_len, 2u);
        (void)snprintf(line, sizeof line, "MFG %04x len=%u %s", (unsigned)company,
                       (unsigned)adv.mfg_len, uuid);
    } else {
        (void)snprintf(line, sizeof line, "MFG -");
    }
    fit_ascii(line, cols);
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);

    if (adv.svc_data16_len >= 2u) {
        uint16_t uuid16 =
            (uint16_t)(adv.svc_data16[0] | ((uint16_t)adv.svc_data16[1] << 8));
        format_hex_tail(uuid, sizeof uuid, adv.svc_data16, adv.svc_data16_len, 2u);
        (void)snprintf(line, sizeof line, "SVC %04x len=%u %s", (unsigned)uuid16,
                       (unsigned)adv.svc_data16_len, uuid);
    } else {
        (void)snprintf(line, sizeof line, "SVC -");
    }
    fit_ascii(line, cols);
    gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);

    (void)snprintf(line, sizeof line, "BEACON %s",
                       adv.beacon != BLE_BEACON_NONE ? ble_beacon_str(adv.beacon) : "-");
    fit_ascii(line, cols);
    gfx_text(s, &gfx_font_mono10, x, y, line,
             adv.beacon != BLE_BEACON_NONE ? AKN_THEME_ACTIVE : AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 16);
    gfx_text(s, &gfx_font_mono10, x, y, "OK: GATT explore", AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    gfx_text(s, &gfx_font_mono10, x, y, "RIGHT: conn flood", AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    gfx_text(s, &gfx_font_mono10, x, y, "BACK: scanner", AKN_THEME_FG, AKN_THEME_BG, true);
}

/* ---- spam setup -------------------------------------------------------------------------- */

static ble_spam_cfg_t build_cfg(void)
{
    ble_spam_mode_t mode = k_modes[s_mode_sel];
    ble_spam_cfg_t cfg;
    ble_spam_cfg_default(&cfg, mode);
    cfg.req.interval_ms = k_intervals_ms[s_interval_sel];
    cfg.req.duration_ms = k_durations_s[s_duration_sel] * 1000u;
    cfg.req.burst = k_bursts[s_burst_sel];
    if (s_preset_sel != 0u && mode == BLE_SPAM_MODE_IBEACON) {
        static const uint8_t k_uuid_b[BLE_SPAM_IBEACON_UUID_LEN] = {
            0x10, 0x0F, 0x0E, 0x0D, 0x0C, 0x0B, 0x0A, 0x09,
            0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01,
        };
        memcpy(cfg.ibeacon_uuid, k_uuid_b, sizeof k_uuid_b);
        cfg.ibeacon_major = 2u;
        cfg.ibeacon_minor = 2u;
        cfg.ibeacon_tx = -40;
    } else if (s_preset_sel != 0u && mode == BLE_SPAM_MODE_EDDYSTONE) {
        cfg.eddystone_url = "https://akn.example.org/";
        cfg.eddystone_tx = -12;
    }
    return cfg;
}

static bool mode_has_preset(ble_spam_mode_t mode)
{
    return mode == BLE_SPAM_MODE_IBEACON || mode == BLE_SPAM_MODE_EDDYSTONE;
}

static const char *setup_value(size_t row)
{
    switch (row) {
        case ROW_MODE:
            return k_mode_labels[s_mode_sel];
        case ROW_PRESET:
            if (!mode_has_preset(k_modes[s_mode_sel])) {
                return "-";
            }
            return s_preset_sel == 0u ? "A" : "B";
        case ROW_INTERVAL:
            (void)snprintf(s_val, sizeof s_val, "%ums", (unsigned)k_intervals_ms[s_interval_sel]);
            return s_val;
        case ROW_DURATION:
            (void)snprintf(s_val, sizeof s_val, "%lus", (unsigned long)k_durations_s[s_duration_sel]);
            return s_val;
        case ROW_BURST:
            (void)snprintf(s_val, sizeof s_val, "%u", (unsigned)k_bursts[s_burst_sel]);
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
    static const char *const k_labels[ROW_COUNT] = {"Mode",  "Preset", "Interval",
                                                    "Duration", "Burst", "Start spam"};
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
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X,
                   (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "scan stops while TX runs",
                   AKN_THEME_FG, AKN_THEME_BG, true);
}

static bool row_adjust(size_t row, int dir)
{
    switch (row) {
        case ROW_MODE:
            s_mode_sel = (dir > 0) ? (s_mode_sel + 1u) % SPAM_MODE_CHOICES
                                   : (s_mode_sel + SPAM_MODE_CHOICES - 1u) % SPAM_MODE_CHOICES;
            s_preset_sel = 0u;
            AKN_LOGI("ble", "mode %s", k_mode_labels[s_mode_sel]);
            return true;
        case ROW_PRESET:
            if (!mode_has_preset(k_modes[s_mode_sel])) {
                return false;
            }
            s_preset_sel = s_preset_sel == 0u ? 1u : 0u;
            AKN_LOGI("ble", "preset %s", s_preset_sel == 0u ? "A" : "B");
            return true;
        case ROW_INTERVAL:
            s_interval_sel = (dir > 0) ? (s_interval_sel + 1u) % 4u
                                       : (s_interval_sel + 3u) % 4u;
            AKN_LOGI("ble", "interval %ums", (unsigned)k_intervals_ms[s_interval_sel]);
            return true;
        case ROW_DURATION:
            s_duration_sel = (dir > 0) ? (s_duration_sel + 1u) % 4u
                                       : (s_duration_sel + 3u) % 4u;
            AKN_LOGI("ble", "duration %lus", (unsigned long)k_durations_s[s_duration_sel]);
            return true;
        case ROW_BURST:
            s_burst_sel = (dir > 0) ? (s_burst_sel + 1u) % 3u : (s_burst_sel + 2u) % 3u;
            AKN_LOGI("ble", "burst %u", (unsigned)k_bursts[s_burst_sel]);
            return true;
        case ROW_START:
        case ROW_COUNT:
            return false;
    }
    return false;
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

static void draw_tenths(char *out, size_t n, uint32_t ms)
{
    (void)snprintf(out, n, "%lu.%lu", (unsigned long)(ms / 1000u),
                   (unsigned long)((ms % 1000u) / 100u));
}

static void status_render(akn_screen_t *self, gfx_surface_t *s, bool running)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t cols = text_cols(c, false);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char elapsed[16];
    char remaining[16];

    (void)snprintf(line, sizeof line, "SPAM %s", k_mode_upper[s_mode_sel]);
    draw_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    if (!running) {
        (void)snprintf(line, sizeof line, "STOPPED: %s",
                       ble_spam_stop_reason_str(s_ctrl.stop_reason));
        draw_line(s, x, y, cols, line,
                  s_ctrl.stop_reason == BLE_SPAM_STOP_ERROR ? AKN_THEME_ERROR : AKN_THEME_FG);
        y = (int16_t)(y + 12);
    }
    (void)snprintf(line, sizeof line, "rate=%ums burst=%u", (unsigned)s_ctrl.eff.interval_ms,
                   (unsigned)s_ctrl.eff.burst);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_tenths(elapsed, sizeof elapsed, s_ctrl.elapsed_ms);
    draw_tenths(remaining, sizeof remaining, s_ctrl.remaining_ms);
    (void)snprintf(line, sizeof line, "sent=%lu elapsed=%ss rem=%ss",
                   (unsigned long)s_ctrl.adv_sent, elapsed, remaining);
    draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    if (running) {
        draw_line(s, x, y, cols, "scan off: TX owns radio", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, "BACK stops now", AKN_THEME_FG);
    } else {
        draw_line(s, x, y, cols, "OK/BACK: scanner", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, s_ble_started ? "passive scan resumed" : "passive scan off",
                  AKN_THEME_FG);
    }
}

static void running_render(akn_screen_t *self, gfx_surface_t *s)
{
    status_render(self, s, true);
}

static void stopped_render(akn_screen_t *self, gfx_surface_t *s)
{
    status_render(self, s, false);
}

/* ---- run control ------------------------------------------------------------------------- */

static akn_err_t app_tx(void *ctx, const ble_adv_effective_t *eff, const uint8_t *ad, size_t len)
{
    (void)ctx;
    if (akn_ble_attack_adv_active()) {
        akn_ble_attack_adv_stop();
    }
    return akn_ble_attack_adv_start(eff, ad, len);
}

static void resume_scan(void)
{
    if (s_ble_started) {
        return;
    }
    if (akn_ble_start() == AKN_OK) {
        s_ble_started = true;
        akn_err_t err = ble_spam_ctrl_scan_begin(&s_ctrl);
        if (err != AKN_OK) {
            AKN_LOGW("ble", "scan ownership refused: %s", akn_err_str(err));
        }
        AKN_LOGI("ble", "scan resumed");
    } else {
        AKN_LOGW("ble", "scan restart failed");
    }
}

static void finish_run(void)
{
    ble_tick_stop();
    akn_ble_attack_adv_stop();
    s_running = false;
    s_mode = MODE_STOPPED;
    AKN_LOGI("ble", "stop reason=%s sent=%lu elapsed=%lu remaining=%lu",
             ble_spam_stop_reason_str(s_ctrl.stop_reason), (unsigned long)s_ctrl.adv_sent,
             (unsigned long)s_ctrl.elapsed_ms, (unsigned long)s_ctrl.remaining_ms);
    resume_scan();
    devices_refresh();
    invalidate_all();
}

static void stop_user(void)
{
    if (!s_running) {
        return;
    }
    (void)ble_spam_ctrl_stop_user(&s_ctrl, akn_hal_now_us());
    finish_run();
}

static void step_run(void)
{
    akn_err_t err = ble_spam_ctrl_tick(&s_ctrl, akn_hal_now_us(), app_tx, NULL);
    if (s_ctrl.state == BLE_SPAM_STATE_STOPPED) {
        if (err != AKN_OK) {
            AKN_LOGW("ble", "tx failed: %s", akn_err_str(err));
        }
        finish_run();
        return;
    }
    if (err != AKN_OK) {
        AKN_LOGW("ble", "tick failed: %s", akn_err_str(err));
    }
    invalidate_all();
}

static void start_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        return;
    }
    if (s_ble_started) {
        akn_ble_stop();
        s_ble_started = false;
    }
    ble_spam_ctrl_scan_end(&s_ctrl);
    uint64_t now = akn_hal_now_us();
    akn_err_t err = ble_spam_ctrl_confirm(&s_ctrl, &s_pending_cfg);
    if (err != AKN_OK) {
        AKN_LOGW("ble", "confirm refused: %s", akn_err_str(err));
        resume_scan();
        alert("Invalid setup", "The spam configuration was refused.");
        return;
    }
    err = ble_spam_ctrl_start(&s_ctrl, now);
    if (err != AKN_OK) {
        (void)ble_spam_ctrl_stop(&s_ctrl, now, BLE_SPAM_STOP_NONE);
        AKN_LOGW("ble", "start failed: %s", akn_err_str(err));
        resume_scan();
        alert("Radio busy", "The BLE radio could not start.");
        return;
    }
    err = ble_tick_start();
    if (err != AKN_OK) {
        (void)ble_spam_ctrl_stop_user(&s_ctrl, now);
        AKN_LOGW("ble", "timer failed: %s", akn_err_str(err));
        resume_scan();
        alert("Timer error", "The spam timer could not start.");
        return;
    }
    s_running = true;
    s_mode = MODE_RUNNING;
    AKN_LOGI("ble", "start mode=%s rate=%u duration=%u burst=%u",
             ble_spam_mode_str(s_pending_cfg.mode), (unsigned)s_pending_cfg.req.interval_ms,
             (unsigned)s_pending_cfg.req.duration_ms, (unsigned)s_pending_cfg.req.burst);
    invalidate_all();
}

static void ask_start(void)
{
    ble_spam_cfg_t cfg = build_cfg();
    ble_spam_ctrl_t tmp;
    ble_spam_ctrl_init(&tmp);
    akn_err_t err = ble_spam_ctrl_confirm(&tmp, &cfg);
    if (err != AKN_OK) {
        AKN_LOGW("ble", "setup refused: %s", akn_err_str(err));
        alert("Invalid setup", "Check the spam mode and parameters.");
        return;
    }
    s_pending_cfg = cfg;
    const char *mode = k_mode_labels[s_mode_sel];
    char msg[160];
    uint32_t duration_s = cfg.req.duration_ms / 1000u;
    (void)snprintf(msg, sizeof msg,
                   "mode %s rate %ums\nburst %u duration %lus\n"
                   "TX while scanning is not possible",
                   mode, (unsigned)cfg.req.interval_ms, (unsigned)cfg.req.burst,
                   (unsigned long)duration_s);
    AKN_LOGI("ble", "confirm mode=%s rate=%u duration=%u burst=%u",
             ble_spam_mode_str(cfg.mode), (unsigned)cfg.req.interval_ms,
             (unsigned)cfg.req.duration_ms, (unsigned)cfg.req.burst);
    (void)akn_ui_dialog_confirm("Start BLE spam?", msg, start_confirmed, NULL);
}

static void open_detail(void)
{
    size_t idx = s_list_sel;
    if (idx >= list_device_count()) {
        return;
    }
    s_detail_index = idx;
    s_detail = s_ble.dev[idx];
    ble_adv_t adv;
    memset(&adv, 0, sizeof adv);
    if (s_detail.ad_len > 0u) {
        (void)ble_adv_parse_ad(s_detail.ad, s_detail.ad_len, &adv);
    }
    AKN_LOGI("ble", "detail dev %u type=%u rssi=%d name_len=%u flags=%u uuid16=%u uuid128=%u "
                    "mfg=%u svc=%u beacon=%s",
             (unsigned)(idx + 1u), (unsigned)s_detail.addr_type, s_detail.rssi_last,
             (unsigned)s_detail.name_len, (unsigned)(adv.has_flags ? adv.flags : 0u),
             (unsigned)adv.uuid16_len, (unsigned)adv.uuid128_len, (unsigned)adv.mfg_len,
             (unsigned)adv.svc_data16_len, ble_beacon_str(adv.beacon));
    s_mode = MODE_DETAIL;
    invalidate_all();
}

static void open_spam_setup(void)
{
    s_setup_row = ROW_MODE;
    s_preset_sel = 0u;
    AKN_LOGI("ble", "spam setup mode=%s rate=%u duration=%u burst=%u",
             k_mode_labels[s_mode_sel], (unsigned)k_intervals_ms[s_interval_sel],
             (unsigned)k_durations_s[s_duration_sel], (unsigned)k_bursts[s_burst_sel]);
    s_mode = MODE_SPAM_SETUP;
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

/* ---- connection flood (AKN-0024, ADR-0073) ----------------------------------------------- */

static const char *conn_setup_value(size_t row)
{
    switch (row) {
        case CONN_ROW_INTERVAL:
            (void)snprintf(s_val, sizeof s_val, "%ums",
                           (unsigned)k_conn_intervals_ms[s_conn_interval_sel]);
            return s_val;
        case CONN_ROW_TIMEOUT:
            (void)snprintf(s_val, sizeof s_val, "%ums",
                           (unsigned)k_conn_timeouts_ms[s_conn_timeout_sel]);
            return s_val;
        case CONN_ROW_DURATION:
            (void)snprintf(s_val, sizeof s_val, "%lus",
                           (unsigned long)k_conn_durations_s[s_conn_duration_sel]);
            return s_val;
        case CONN_ROW_ATTEMPTS:
            (void)snprintf(s_val, sizeof s_val, "%u", (unsigned)k_conn_attempts[s_conn_attempts_sel]);
            return s_val;
        case CONN_ROW_START:
            return "OK";
        case CONN_ROW_COUNT:
            break;
    }
    return "";
}

static void conn_setup_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    static const char *const k_labels[CONN_ROW_COUNT] = {"Interval", "Timeout", "Duration",
                                                         "Attempts", "Start flood"};
    int16_t w = c.w;
    for (size_t i = 0u; i < CONN_ROW_COUNT; i++) {
        bool selected = i == s_conn_row;
        uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        int16_t y = (int16_t)(AKN_THEME_STATUSBAR_H + (int16_t)i * AKN_THEME_ROW_H);
        if (selected) {
            gfx_fill(s, (gfx_rect_t){0, y, w, AKN_THEME_ROW_H}, bg);
        }
        int16_t ty = (int16_t)(y + AKN_THEME_ROW_TEXT_Y);
        (void)gfx_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, ty, k_labels[i], fg, bg, true);
        const char *value = conn_setup_value(i);
        int16_t vx = (int16_t)(w - AKN_THEME_TEXT_X - gfx_text_width(&gfx_font_mono16, value));
        (void)gfx_text(s, &gfx_font_mono16, vx, ty, value, fg, bg, true);
    }
    char addr[BLE_SVC_ADDR_STR];
    ble_svc_addr_str(s_conn_target.addr, addr, sizeof addr);
    char line[40];
    (void)snprintf(line, sizeof line, "target %s", addr);
    int16_t y2 = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    int16_t y1 = (int16_t)(y2 - 12);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(y1 - 12), line, AKN_THEME_FG,
                   AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y1, "owned device only", AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y2, "scan stops during flood", AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static void open_conn_setup(void)
{
    s_conn_target = s_detail;
    s_conn_row = CONN_ROW_INTERVAL;
    s_conn_interval_sel = CONN_INTERVAL_DEFAULT;
    s_conn_timeout_sel = CONN_TIMEOUT_DEFAULT;
    s_conn_duration_sel = CONN_DURATION_DEFAULT;
    s_conn_attempts_sel = CONN_ATTEMPTS_DEFAULT;
    AKN_LOGI("ble", "conn setup dev=%u type=%u interval=%u timeout=%u duration=%u attempts=%u",
             (unsigned)(s_detail_index + 1u), (unsigned)s_conn_target.addr_type,
             (unsigned)k_conn_intervals_ms[s_conn_interval_sel],
             (unsigned)k_conn_timeouts_ms[s_conn_timeout_sel],
             (unsigned)k_conn_durations_s[s_conn_duration_sel],
             (unsigned)k_conn_attempts[s_conn_attempts_sel]);
    s_mode = MODE_CONN_SETUP;
    invalidate_all();
}

static bool conn_row_adjust(size_t row, int dir)
{
    size_t *sel = NULL;
    size_t count = 0u;
    const char *what = "";
    switch (row) {
        case CONN_ROW_INTERVAL:
            sel = &s_conn_interval_sel;
            count = sizeof k_conn_intervals_ms / sizeof k_conn_intervals_ms[0];
            what = "interval";
            break;
        case CONN_ROW_TIMEOUT:
            sel = &s_conn_timeout_sel;
            count = sizeof k_conn_timeouts_ms / sizeof k_conn_timeouts_ms[0];
            what = "timeout";
            break;
        case CONN_ROW_DURATION:
            sel = &s_conn_duration_sel;
            count = sizeof k_conn_durations_s / sizeof k_conn_durations_s[0];
            what = "duration";
            break;
        case CONN_ROW_ATTEMPTS:
            sel = &s_conn_attempts_sel;
            count = sizeof k_conn_attempts / sizeof k_conn_attempts[0];
            what = "attempts";
            break;
        case CONN_ROW_START:
        case CONN_ROW_COUNT:
            return false;
    }
    *sel = dir > 0 ? (*sel + 1u) % count : (*sel + count - 1u) % count;
    AKN_LOGI("ble", "conn %s %s", what, conn_setup_value(row));
    return true;
}

static conn_flood_request_t conn_build_request(void)
{
    conn_flood_request_t req;
    memset(&req, 0, sizeof req);
    memcpy(req.addr, s_conn_target.addr, sizeof req.addr);
    req.addr_type = s_conn_target.addr_type;
    req.interval_ms = k_conn_intervals_ms[s_conn_interval_sel];
    req.timeout_ms = k_conn_timeouts_ms[s_conn_timeout_sel];
    req.duration_ms = k_conn_durations_s[s_conn_duration_sel] * 1000u;
    req.max_attempts = k_conn_attempts[s_conn_attempts_sel];
    return req;
}

static void conn_finish_run(void)
{
    ble_tick_stop();
    akn_ble_gatt_port_conn_cancel();
    s_conn_running = false;
    s_mode = MODE_CONN_STOPPED;
    AKN_LOGI("ble", "conn stop reason=%s attempts=%lu connected=%lu errors=%lu elapsed=%lu "
                    "remaining=%lu",
             conn_flood_stop_reason_str(s_conn.stop_reason), (unsigned long)s_conn.attempts,
             (unsigned long)s_conn.connected, (unsigned long)s_conn.errors,
             (unsigned long)s_conn.elapsed_ms, (unsigned long)s_conn.remaining_ms);
    resume_scan();
    devices_refresh();
    invalidate_all();
}

static void conn_start_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("ble", "conn start cancelled");
        return;
    }
    if (s_ble_started) {
        akn_ble_stop();
        s_ble_started = false;
    }
    ble_spam_ctrl_scan_end(&s_ctrl);
    uint64_t now = akn_hal_now_us();
    akn_err_t err = conn_flood_ctrl_confirm(&s_conn, &s_conn_pending);
    if (err != AKN_OK) {
        AKN_LOGW("ble", "conn confirm refused: %s", akn_err_str(err));
        resume_scan();
        alert("Invalid setup", "The connection flood configuration was refused.");
        return;
    }
    err = conn_flood_ctrl_start(&s_conn, now);
    if (err != AKN_OK) {
        (void)conn_flood_ctrl_stop(&s_conn, now, CONN_FLOOD_STOP_NONE);
        AKN_LOGW("ble", "conn start failed: %s", akn_err_str(err));
        resume_scan();
        alert("Radio busy", "The BLE radio could not start the flood.");
        return;
    }
    akn_gatt_conn_status_t cst;
    akn_ble_gatt_port_conn_status_copy(&cst);
    s_conn_seq_seen = cst.result_seq;
    err = ble_tick_start();
    if (err != AKN_OK) {
        (void)conn_flood_ctrl_stop_user(&s_conn, now);
        akn_ble_gatt_port_conn_cancel();
        AKN_LOGW("ble", "conn timer failed: %s", akn_err_str(err));
        resume_scan();
        alert("Timer error", "The connection flood timer could not start.");
        return;
    }
    s_conn_running = true;
    s_mode = MODE_CONN_RUNNING;
    AKN_LOGI("ble", "conn start dev=%u type=%u interval=%u timeout=%u duration=%u attempts=%u",
             (unsigned)(s_detail_index + 1u), (unsigned)s_conn_target.addr_type,
             (unsigned)s_conn_pending.interval_ms, (unsigned)s_conn_pending.timeout_ms,
             (unsigned)s_conn_pending.duration_ms, (unsigned)s_conn_pending.max_attempts);
    invalidate_all();
}

static void conn_ask_start(void)
{
    conn_flood_request_t req = conn_build_request();
    conn_flood_ctrl_t tmp;
    conn_flood_ctrl_init(&tmp);
    akn_err_t err = conn_flood_ctrl_confirm(&tmp, &req);
    if (err != AKN_OK) {
        AKN_LOGW("ble", "conn setup refused: %s", akn_err_str(err));
        alert("Invalid setup", "Check the connection flood parameters.");
        return;
    }
    s_conn_pending = req;
    char addr[BLE_SVC_ADDR_STR];
    ble_svc_addr_str(req.addr, addr, sizeof addr);
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "target %s\nowned device only\nint %ums t/o %ums\ndur %lus max %u\n"
                   "scan stops during flood",
                   addr, (unsigned)req.interval_ms, (unsigned)req.timeout_ms,
                   (unsigned long)(req.duration_ms / 1000u), (unsigned)req.max_attempts);
    AKN_LOGI("ble", "conn confirm dev=%u type=%u interval=%u timeout=%u duration=%u attempts=%u",
             (unsigned)(s_detail_index + 1u), (unsigned)req.addr_type,
             (unsigned)req.interval_ms, (unsigned)req.timeout_ms, (unsigned)req.duration_ms,
             (unsigned)req.max_attempts);
    (void)akn_ui_dialog_confirm("Start conn flood?", msg, conn_start_confirmed, NULL);
}

static akn_err_t conn_attempt_cb(void *ctx, const uint8_t addr[6], uint8_t addr_type,
                                 uint32_t timeout_ms)
{
    (void)ctx;
    return akn_ble_gatt_port_conn_attempt(addr, addr_type, timeout_ms);
}

static void conn_cancel_cb(void *ctx)
{
    (void)ctx;
    akn_ble_gatt_port_conn_cancel();
}

static void step_conn(void)
{
    uint64_t now = akn_hal_now_us();
    akn_gatt_conn_status_t st;
    akn_ble_gatt_port_conn_status_copy(&st);
    if (st.result_seq != s_conn_seq_seen) {
        s_conn_seq_seen = st.result_seq;
        conn_flood_result_t r = CONN_FLOOD_RESULT_FAILED;
        if (st.result == AKN_GATT_CONN_RESULT_CONNECTED) {
            r = CONN_FLOOD_RESULT_CONNECTED;
        } else if (st.result == AKN_GATT_CONN_RESULT_TIMEOUT) {
            r = CONN_FLOOD_RESULT_TIMEOUT;
        }
        (void)conn_flood_ctrl_result(&s_conn, now, r);
    }
    akn_err_t err =
        conn_flood_ctrl_tick(&s_conn, now, conn_attempt_cb, conn_cancel_cb, NULL);
    if (s_conn.state == CONN_FLOOD_STATE_STOPPED) {
        if (err != AKN_OK) {
            AKN_LOGW("ble", "conn flood failed: %s", akn_err_str(err));
        }
        conn_finish_run();
        return;
    }
    if (err != AKN_OK) {
        AKN_LOGW("ble", "conn tick failed: %s", akn_err_str(err));
    }
    invalidate_all();
}

static void conn_stop_user(void)
{
    if (!s_conn_running) {
        return;
    }
    (void)conn_flood_ctrl_stop_user(&s_conn, akn_hal_now_us());
    akn_ble_gatt_port_conn_cancel();
    conn_finish_run();
}

static void conn_status_render(akn_screen_t *self, gfx_surface_t *s, bool running)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t cols = text_cols(c, false);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char addr[BLE_SVC_ADDR_STR];
    ble_svc_addr_str(s_conn_target.addr, addr, sizeof addr);
    (void)snprintf(line, sizeof line, "CONN FLOOD %s", addr);
    draw_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "owned device only", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    if (!running) {
        (void)snprintf(line, sizeof line, "STOPPED: %s",
                       conn_flood_stop_reason_str(s_conn.stop_reason));
        draw_line(s, x, y, cols, line,
                  s_conn.stop_reason == CONN_FLOOD_STOP_ERROR ? AKN_THEME_ERROR : AKN_THEME_FG);
        y = (int16_t)(y + 12);
    }
    (void)snprintf(line, sizeof line, "attempts=%lu ok=%lu err=%lu",
                   (unsigned long)s_conn.attempts, (unsigned long)s_conn.connected,
                   (unsigned long)s_conn.errors);
    draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    char elapsed[16];
    char remaining[16];
    draw_tenths(elapsed, sizeof elapsed, s_conn.elapsed_ms);
    draw_tenths(remaining, sizeof remaining, s_conn.remaining_ms);
    (void)snprintf(line, sizeof line, "elapsed=%ss rem=%ss", elapsed, remaining);
    draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "int=%ums t/o=%ums",
                   (unsigned)s_conn.eff.interval_ms, (unsigned)s_conn.eff.timeout_ms);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    if (running) {
        draw_line(s, x, y, cols, "scan off: conn owns radio", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, "BACK stops now", AKN_THEME_FG);
    } else {
        draw_line(s, x, y, cols, "OK/BACK: scanner", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, s_ble_started ? "passive scan resumed" : "passive scan off",
                  AKN_THEME_FG);
    }
}

static void conn_running_render(akn_screen_t *self, gfx_surface_t *s)
{
    conn_status_render(self, s, true);
}

static void conn_stopped_render(akn_screen_t *self, gfx_surface_t *s)
{
    conn_status_render(self, s, false);
}

/* ---- GATT explorer (AKN-0012, ADR-0062) -------------------------------------------------- */

#define GATT_ROW_H 24

static akn_gatt_disconnect_reason_t gatt_map_port_reason(akn_gatt_port_reason_t r)
{
    switch (r) {
        case AKN_GATT_PORT_REASON_USER:
            return AKN_GATT_DISC_USER;
        case AKN_GATT_PORT_REASON_TIMEOUT:
            return AKN_GATT_DISC_TIMEOUT;
        case AKN_GATT_PORT_REASON_REMOTE:
            return AKN_GATT_DISC_REMOTE;
        case AKN_GATT_PORT_REASON_ERROR:
            return AKN_GATT_DISC_ERROR;
        case AKN_GATT_PORT_REASON_NONE:
            break;
    }
    return AKN_GATT_DISC_ERROR;
}

static uint16_t gatt_list_rows(gfx_rect_t c)
{
    int16_t footer_y = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    int16_t list_y = (int16_t)(c.y + 16);
    int16_t avail = (int16_t)(footer_y - list_y);
    if (avail < GATT_ROW_H) {
        return 1u;
    }
    return (uint16_t)(avail / GATT_ROW_H);
}

static void gatt_scroll_to(uint16_t sel, uint16_t *top, uint16_t rows)
{
    if (sel < *top) {
        *top = sel;
    } else if (sel >= *top + rows) {
        *top = (uint16_t)(sel + 1u - rows);
    }
}

static void gatt_draw_footer(gfx_surface_t *s, gfx_rect_t c, int16_t cols, const char *text)
{
    char line[96];
    (void)snprintf(line, sizeof line, "%s", text);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, (int16_t)(c.x + AKN_THEME_TEXT_X),
                   (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), line, AKN_THEME_FG,
                   AKN_THEME_BG, true);
}

static const akn_gatt_chr_t *gatt_selected_chr(void)
{
    const akn_gatt_service_t *svc = akn_gatt_model_service(&s_gatt_model, s_gatt_svc_index);
    if (svc == NULL || s_gatt_chr_sel >= svc->chr_count) {
        return NULL;
    }
    return akn_gatt_model_chr(&s_gatt_model, (uint16_t)(svc->chr_first + s_gatt_chr_sel));
}

static void gatt_stop_radio(void)
{
    ble_tick_stop();
    ble_spam_ctrl_connect_end(&s_ctrl);
    s_gatt_active = false;
}

static void gatt_leave_to_scan(void)
{
    if (s_gatt_active) {
        akn_ble_gatt_port_cancel();
    }
    gatt_stop_radio();
    akn_gatt_ctrl_init(&s_gatt);
    s_gatt_read_waiting = false;
    s_gatt_read_done = false;
    s_gatt_read_ok = false;
    AKN_LOGI("ble", "gatt closed");
    s_mode = MODE_SCAN;
    resume_scan();
    devices_refresh();
    invalidate_all();
}

static void gatt_user_disconnect(void)
{
    bool changed = akn_gatt_ctrl_cancel(&s_gatt);
    if (s_gatt_active) {
        akn_ble_gatt_port_cancel();
    }
    gatt_stop_radio();
    s_gatt_read_waiting = false;
    AKN_LOGI("ble", "gatt disconnect reason=%s",
             akn_gatt_disconnect_reason_str(changed ? s_gatt.reason : AKN_GATT_DISC_USER));
    s_mode = MODE_GATT_DISCONNECTED;
    invalidate_all();
}

static void gatt_port_ended(akn_gatt_port_reason_t pr)
{
    akn_gatt_disconnect_reason_t r = gatt_map_port_reason(pr);
    if (!akn_gatt_ctrl_disconnected(&s_gatt, r)) {
        return; /* already ended by user cancel or timeout */
    }
    gatt_stop_radio();
    s_gatt_read_waiting = false;
    AKN_LOGI("ble", "gatt disconnect reason=%s", akn_gatt_disconnect_reason_str(s_gatt.reason));
    s_mode = MODE_GATT_DISCONNECTED;
    invalidate_all();
}

static void gatt_poll(uint32_t now_ms)
{
    akn_gatt_port_status_t st;
    akn_ble_gatt_port_status_copy(&st);
    bool changed = false;

    if (s_gatt.state == AKN_GATT_STATE_CONNECTING) {
        if (st.state == AKN_GATT_PORT_DISCOVERING) {
            if (akn_gatt_ctrl_connected(&s_gatt, now_ms) == AKN_OK) {
                AKN_LOGI("ble", "gatt connected");
                s_mode = MODE_GATT_DISCOVERING;
                changed = true;
            }
        } else if (st.state == AKN_GATT_PORT_DISCONNECTED) {
            gatt_port_ended(st.reason);
            return;
        }
    } else if (s_gatt.state == AKN_GATT_STATE_DISCOVERING) {
        if (st.state == AKN_GATT_PORT_READY) {
            if (akn_gatt_ctrl_discovered(&s_gatt) == AKN_OK) {
                if (!akn_ble_gatt_port_model_copy(&s_gatt_model)) {
                    akn_gatt_model_init(&s_gatt_model);
                }
                s_gatt_svc_sel = 0u;
                s_gatt_svc_top = 0u;
                s_gatt_svc_index = 0u;
                s_gatt_chr_sel = 0u;
                s_gatt_chr_top = 0u;
                AKN_LOGI("ble", "gatt ready services=%u chrs=%u",
                         (unsigned)s_gatt_model.svc_count,
                         (unsigned)s_gatt_model.chr_count);
                s_mode = MODE_GATT_SERVICES;
                changed = true;
            }
        } else if (st.state == AKN_GATT_PORT_DISCONNECTED) {
            gatt_port_ended(st.reason);
            return;
        }
    }

    if (s_gatt.state == AKN_GATT_STATE_CONNECTING || s_gatt.state == AKN_GATT_STATE_DISCOVERING) {
        akn_gatt_state_t prior = s_gatt.state;
        if (akn_gatt_ctrl_tick(&s_gatt, now_ms)) {
            AKN_LOGW("ble", "gatt timeout state=%s", akn_gatt_state_str(prior));
            akn_ble_gatt_port_cancel();
            gatt_stop_radio();
            s_gatt_read_waiting = false;
            AKN_LOGI("ble", "gatt disconnect reason=%s",
                     akn_gatt_disconnect_reason_str(s_gatt.reason));
            s_mode = MODE_GATT_DISCONNECTED;
            invalidate_all();
            return;
        }
    }

    if (s_gatt.state == AKN_GATT_STATE_READY) {
        if (st.state == AKN_GATT_PORT_DISCONNECTED) {
            gatt_port_ended(st.reason);
            return;
        }
        if (st.read_seq != s_gatt_read_seq_seen) {
            s_gatt_read_seq_seen = st.read_seq;
            s_gatt_read_waiting = false;
            s_gatt_read_done = true;
            s_gatt_read_ok = st.read_ok;
            s_gatt_read_handle = st.read_handle;
            s_gatt_read_len = st.read_len;
            memcpy(s_gatt_read_data, st.read_data, sizeof s_gatt_read_data);
            char val[AKN_GATT_VALUE_STR];
            if (st.read_ok &&
                akn_gatt_format_value(st.read_data, st.read_len, val, sizeof val) != AKN_OK) {
                (void)snprintf(val, sizeof val, "-");
            }
            if (st.read_ok) {
                AKN_LOGI("ble", "gatt read result ok=1 handle=%u len=%u data=%s",
                         (unsigned)st.read_handle, (unsigned)st.read_len, val);
            } else {
                AKN_LOGW("ble", "gatt read result ok=0 handle=%u", (unsigned)st.read_handle);
            }
            changed = true;
        }
    }

    if (changed) {
        invalidate_all();
    }
}

static void gatt_service_move(int dir)
{
    uint16_t count = s_gatt_model.svc_count;
    if (count == 0u) {
        return;
    }
    uint16_t sel = s_gatt_svc_sel;
    if (dir > 0) {
        sel = (uint16_t)((sel + 1u) % count);
    } else {
        sel = (uint16_t)((sel + count - 1u) % count);
    }
    s_gatt_svc_sel = sel;
    gatt_scroll_to(sel, &s_gatt_svc_top, gatt_list_rows(akn_ui_content_rect()));
    akn_buzzer_click();
    invalidate_all();
}

static void gatt_chr_move(int dir)
{
    const akn_gatt_service_t *svc = akn_gatt_model_service(&s_gatt_model, s_gatt_svc_index);
    if (svc == NULL || svc->chr_count == 0u) {
        return;
    }
    uint16_t sel = s_gatt_chr_sel;
    if (dir > 0) {
        sel = (uint16_t)((sel + 1u) % svc->chr_count);
    } else {
        sel = (uint16_t)((sel + svc->chr_count - 1u) % svc->chr_count);
    }
    s_gatt_chr_sel = sel;
    gatt_scroll_to(sel, &s_gatt_chr_top, gatt_list_rows(akn_ui_content_rect()));
    akn_buzzer_click();
    invalidate_all();
}

static void gatt_open_chars(void)
{
    const akn_gatt_service_t *svc = akn_gatt_model_service(&s_gatt_model, s_gatt_svc_sel);
    if (svc == NULL) {
        akn_buzzer_reject();
        return;
    }
    s_gatt_svc_index = s_gatt_svc_sel;
    s_gatt_chr_sel = 0u;
    s_gatt_chr_top = 0u;
    AKN_LOGI("ble", "gatt service sel=%u chrs=%u", (unsigned)s_gatt_svc_index,
             (unsigned)svc->chr_count);
    s_mode = MODE_GATT_CHARS;
    akn_buzzer_click();
    invalidate_all();
}

static void gatt_read_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        return;
    }
    const akn_gatt_chr_t *c = gatt_selected_chr();
    if (c == NULL) {
        return;
    }
    AKN_LOGI("ble", "gatt read confirm handle=%u", (unsigned)c->val_handle);
    akn_err_t err = akn_ble_gatt_port_read(c->val_handle);
    if (err != AKN_OK) {
        AKN_LOGW("ble", "gatt read failed: %s", akn_err_str(err));
        alert("Read failed", "The read request was refused.");
        return;
    }
    s_gatt_read_waiting = true;
    s_gatt_read_done = false;
    AKN_LOGI("ble", "gatt read start handle=%u", (unsigned)c->val_handle);
    invalidate_all();
}

static void gatt_ask_read(void)
{
    const akn_gatt_chr_t *c = gatt_selected_chr();
    if (c == NULL) {
        return;
    }
    if (!akn_gatt_props_has_read(c->properties)) {
        AKN_LOGW("ble", "gatt read refused no-read");
        alert("Not readable", "This characteristic has no READ property.");
        return;
    }
    char msg[96];
    (void)snprintf(msg, sizeof msg, "handle=0x%04x\nexplicit read only", (unsigned)c->val_handle);
    (void)akn_ui_dialog_confirm("Read characteristic?", msg, gatt_read_confirmed, NULL);
}

static void gatt_connect_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        return;
    }
    if (s_ble_started) {
        akn_ble_stop();
        s_ble_started = false;
    }
    ble_spam_ctrl_scan_end(&s_ctrl);
    akn_err_t err = ble_spam_ctrl_connect_begin(&s_ctrl);
    if (err != AKN_OK) {
        AKN_LOGW("ble", "gatt radio busy: %s", akn_err_str(err));
        resume_scan();
        alert("Radio busy", "The BLE radio is not available for a connection.");
        return;
    }
    akn_gatt_ctrl_init(&s_gatt);
    uint32_t now_ms = (uint32_t)(akn_hal_now_us() / 1000u);
    err = akn_gatt_ctrl_connect(&s_gatt, now_ms);
    if (err != AKN_OK) {
        ble_spam_ctrl_connect_end(&s_ctrl);
        resume_scan();
        alert("Connection failed", "Could not start a BLE connection.");
        return;
    }
    s_gatt_active = true;
    s_gatt_read_waiting = false;
    s_gatt_read_done = false;
    s_gatt_read_ok = false;
    s_gatt_read_seq_seen = 0u;
    err = akn_ble_gatt_port_connect(s_gatt_target.addr, s_gatt_target.addr_type);
    if (err != AKN_OK) {
        AKN_LOGW("ble", "gatt connect failed: %s", akn_err_str(err));
        (void)akn_gatt_ctrl_disconnected(&s_gatt, AKN_GATT_DISC_ERROR);
        gatt_stop_radio();
        resume_scan();
        alert("Connection failed", "Could not start a BLE connection.");
        return;
    }
    err = ble_tick_start();
    if (err != AKN_OK) {
        AKN_LOGW("ble", "gatt timer failed: %s", akn_err_str(err));
        akn_ble_gatt_port_cancel();
        (void)akn_gatt_ctrl_disconnected(&s_gatt, AKN_GATT_DISC_ERROR);
        gatt_stop_radio();
        resume_scan();
        alert("Timer error", "The GATT timer could not start.");
        return;
    }
    AKN_LOGI("ble", "gatt connect started type=%u", (unsigned)s_gatt_target.addr_type);
    s_mode = MODE_GATT_CONNECTING;
    invalidate_all();
}

static void ask_gatt_connect(void)
{
    s_gatt_target = s_detail;
    char addr[BLE_SVC_ADDR_STR];
    ble_svc_addr_str(s_detail.addr, addr, sizeof addr);
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "connect to %s\nowned/target device only\nscan stops while connected", addr);
    AKN_LOGI("ble", "gatt confirm dev=%u type=%u", (unsigned)(s_detail_index + 1u),
             (unsigned)s_detail.addr_type);
    (void)akn_ui_dialog_confirm("Connect to BLE device?", msg, gatt_connect_confirmed, NULL);
}

static void gatt_progress_render(akn_screen_t *self, gfx_surface_t *s, bool discovering)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t cols = text_cols(c, false);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char addr[BLE_SVC_ADDR_STR];
    ble_svc_addr_str(s_gatt_target.addr, addr, sizeof addr);
    (void)snprintf(line, sizeof line, "GATT %s", discovering ? "DISCOVER" : "CONNECT");
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_ACCENT, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "ADDR %s", addr);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "TYPE %s", addr_type_label(s_gatt_target.addr_type));
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, discovering ? "DISCOVERING services..." : "CONNECTING...",
                   AKN_THEME_ACTIVE, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    uint32_t timeout_ms =
        discovering ? AKN_GATT_DISCOVERY_TIMEOUT_MS : AKN_GATT_CONNECT_TIMEOUT_MS;
    (void)snprintf(line, sizeof line, "timeout %lus", (unsigned long)(timeout_ms / 1000u));
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "scan off while connected", AKN_THEME_FG,
                   AKN_THEME_BG, true);
    gatt_draw_footer(s, c, cols, "BACK: cancel");
}

static void gatt_services_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t cols = text_cols(c, false);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    char line[96];
    (void)snprintf(line, sizeof line, "GATT services=%u", (unsigned)s_gatt_model.svc_count);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(c.y + 4), line, AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    if (s_gatt_model.svc_count == 0u) {
        (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(c.y + 20), "no services found",
                       AKN_THEME_FG, AKN_THEME_BG, true);
    } else {
        uint16_t rows = gatt_list_rows(c);
        for (uint16_t i = 0u; i < rows && s_gatt_svc_top + i < s_gatt_model.svc_count; i++) {
            uint16_t idx = (uint16_t)(s_gatt_svc_top + i);
            const akn_gatt_service_t *svc = &s_gatt_model.svc[idx];
            bool selected = idx == s_gatt_svc_sel;
            uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
            uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
            int16_t y = (int16_t)(c.y + 16 + (int16_t)i * GATT_ROW_H);
            if (selected) {
                gfx_fill(s, (gfx_rect_t){c.x, y, c.w, GATT_ROW_H}, bg);
            }
            char uuid[AKN_GATT_UUID_STR];
            if (akn_gatt_uuid_str(&svc->uuid, uuid, sizeof uuid) != AKN_OK) {
                (void)snprintf(uuid, sizeof uuid, "-");
            }
            fit_ascii(uuid, cols);
            (void)gfx_text(s, &gfx_font_mono10, x, y, uuid, fg, bg, true);
            (void)snprintf(line, sizeof line, "h=%04x-%04x n=%u",
                           (unsigned)svc->start_handle, (unsigned)svc->end_handle,
                           (unsigned)svc->chr_count);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(y + 10), line, fg, bg, true);
        }
    }
    gatt_draw_footer(s, c, cols, "OK: chars  BACK: disconnect");
}

static void gatt_chars_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t cols = text_cols(c, false);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    char line[96];
    const akn_gatt_service_t *svc = akn_gatt_model_service(&s_gatt_model, s_gatt_svc_index);
    uint16_t count = svc != NULL ? svc->chr_count : 0u;
    (void)snprintf(line, sizeof line, "SVC %u chrs=%u", (unsigned)s_gatt_svc_index,
                   (unsigned)count);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(c.y + 4), line, AKN_THEME_ACCENT,
                   AKN_THEME_BG, true);
    if (count == 0u) {
        (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(c.y + 20), "no characteristics",
                       AKN_THEME_FG, AKN_THEME_BG, true);
    } else {
        uint16_t rows = gatt_list_rows(c);
        for (uint16_t i = 0u; i < rows && s_gatt_chr_top + i < count; i++) {
            uint16_t rel = (uint16_t)(s_gatt_chr_top + i);
            const akn_gatt_chr_t *chr =
                akn_gatt_model_chr(&s_gatt_model, (uint16_t)(svc->chr_first + rel));
            if (chr == NULL) {
                break;
            }
            bool selected = rel == s_gatt_chr_sel;
            uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
            uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
            int16_t y = (int16_t)(c.y + 16 + (int16_t)i * GATT_ROW_H);
            if (selected) {
                gfx_fill(s, (gfx_rect_t){c.x, y, c.w, GATT_ROW_H}, bg);
            }
            char uuid[AKN_GATT_UUID_STR];
            if (akn_gatt_uuid_str(&chr->uuid, uuid, sizeof uuid) != AKN_OK) {
                (void)snprintf(uuid, sizeof uuid, "-");
            }
            fit_ascii(uuid, cols);
            (void)gfx_text(s, &gfx_font_mono10, x, y, uuid, fg, bg, true);
            char props[AKN_GATT_PROPS_STR];
            if (akn_gatt_props_str(chr->properties, props, sizeof props) != AKN_OK) {
                (void)snprintf(props, sizeof props, "-");
            }
            (void)snprintf(line, sizeof line, "h=%04x %s", (unsigned)chr->val_handle, props);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(y + 10), line, fg, bg, true);
        }
    }
    gatt_draw_footer(s, c, cols, "OK: detail  BACK: services");
}

static void gatt_char_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t cols = text_cols(c, false);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    const akn_gatt_chr_t *chr = gatt_selected_chr();
    (void)gfx_text(s, &gfx_font_mono10, x, y, "CHARACTERISTIC", AKN_THEME_ACCENT, AKN_THEME_BG,
                   true);
    y = (int16_t)(y + 12);
    if (chr == NULL) {
        (void)gfx_text(s, &gfx_font_mono10, x, y, "not available", AKN_THEME_FG, AKN_THEME_BG,
                       true);
        gatt_draw_footer(s, c, cols, "BACK: chars");
        return;
    }
    char uuid[AKN_GATT_UUID_STR];
    if (akn_gatt_uuid_str(&chr->uuid, uuid, sizeof uuid) != AKN_OK) {
        (void)snprintf(uuid, sizeof uuid, "-");
    }
    (void)snprintf(line, sizeof line, "UUID %s", uuid);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "HANDLE def=%04x val=%04x", (unsigned)chr->def_handle,
                   (unsigned)chr->val_handle);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    char props[AKN_GATT_PROPS_STR];
    if (akn_gatt_props_str(chr->properties, props, sizeof props) != AKN_OK) {
        (void)snprintf(props, sizeof props, "-");
    }
    (void)snprintf(line, sizeof line, "PROPS %s", props);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    if (s_gatt_read_waiting) {
        (void)gfx_text(s, &gfx_font_mono10, x, y, "READING...", AKN_THEME_ACTIVE, AKN_THEME_BG,
                       true);
        y = (int16_t)(y + 12);
    } else if (s_gatt_read_done && s_gatt_read_handle == chr->val_handle) {
        if (s_gatt_read_ok) {
            char val[AKN_GATT_VALUE_STR];
            if (akn_gatt_format_value(s_gatt_read_data, s_gatt_read_len, val, sizeof val) !=
                AKN_OK) {
                (void)snprintf(val, sizeof val, "-");
            }
            (void)snprintf(line, sizeof line, "VAL %s", val);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_ACTIVE, AKN_THEME_BG, true);
        } else {
            (void)gfx_text(s, &gfx_font_mono10, x, y, "READ failed", AKN_THEME_ERROR,
                           AKN_THEME_BG, true);
        }
        y = (int16_t)(y + 12);
    }
    bool readable = akn_gatt_props_has_read(chr->properties);
    gatt_draw_footer(s, c, cols, readable ? "OK: read  BACK: chars" : "no READ prop  BACK: chars");
}

static void gatt_disconnected_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t cols = text_cols(c, false);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    (void)gfx_text(s, &gfx_font_mono10, x, y, "GATT DISCONNECTED", AKN_THEME_ACCENT, AKN_THEME_BG,
                   true);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "REASON %s", akn_gatt_disconnect_reason_str(s_gatt.reason));
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    const char *msg;
    switch (s_gatt.reason) {
        case AKN_GATT_DISC_USER:
            msg = "closed by user";
            break;
        case AKN_GATT_DISC_TIMEOUT:
            msg = "timed out";
            break;
        case AKN_GATT_DISC_REMOTE:
            msg = "device disconnected";
            break;
        case AKN_GATT_DISC_ERROR:
            msg = "connection failed";
            break;
        case AKN_GATT_DISC_NONE:
            msg = "-";
            break;
        default:
            msg = "-";
            break;
    }
    uint16_t fg = (s_gatt.reason == AKN_GATT_DISC_ERROR ||
                   s_gatt.reason == AKN_GATT_DISC_TIMEOUT)
                      ? AKN_THEME_ERROR
                      : AKN_THEME_FG;
    (void)gfx_text(s, &gfx_font_mono10, x, y, msg, fg, AKN_THEME_BG, true);
    gatt_draw_footer(s, c, cols, "OK/BACK: scanner");
}

static bool gatt_event(const akn_event_t *e)
{
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    bool press_or_repeat = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    bool short_press = e->key.action == AKN_KEY_SHORT;
    akn_key_t key = (akn_key_t)e->key.key;

    switch (s_mode) {
        case MODE_GATT_CONNECTING:
        case MODE_GATT_DISCOVERING:
            if (short_press && key == AKN_KEY_BACK) {
                gatt_user_disconnect();
            }
            return true;
        case MODE_GATT_SERVICES:
            if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
                if (press_or_repeat) {
                    gatt_service_move(key == AKN_KEY_DOWN ? 1 : -1);
                }
                return true;
            }
            if (short_press && key == AKN_KEY_OK) {
                gatt_open_chars();
                return true;
            }
            if (short_press && key == AKN_KEY_BACK) {
                gatt_user_disconnect();
                return true;
            }
            return true;
        case MODE_GATT_CHARS:
            if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
                if (press_or_repeat) {
                    gatt_chr_move(key == AKN_KEY_DOWN ? 1 : -1);
                }
                return true;
            }
            if (short_press && key == AKN_KEY_OK) {
                const akn_gatt_chr_t *chr = gatt_selected_chr();
                if (chr == NULL) {
                    akn_buzzer_reject();
                } else {
                    AKN_LOGI("ble", "gatt char props=%u", (unsigned)chr->properties);
                    s_mode = MODE_GATT_CHAR;
                    akn_buzzer_click();
                    invalidate_all();
                }
                return true;
            }
            if (short_press && key == AKN_KEY_BACK) {
                s_gatt_svc_sel = s_gatt_svc_index;
                s_mode = MODE_GATT_SERVICES;
                akn_buzzer_click();
                invalidate_all();
                return true;
            }
            return true;
        case MODE_GATT_CHAR:
            if (short_press && key == AKN_KEY_OK) {
                gatt_ask_read();
                return true;
            }
            if (short_press && key == AKN_KEY_BACK) {
                s_mode = MODE_GATT_CHARS;
                akn_buzzer_click();
                invalidate_all();
                return true;
            }
            return true;
        case MODE_GATT_DISCONNECTED:
            if (short_press && (key == AKN_KEY_OK || key == AKN_KEY_BACK)) {
                gatt_leave_to_scan();
            }
            return true;
        case MODE_SCAN:
        case MODE_DETAIL:
        case MODE_SPAM_SETUP:
        case MODE_RUNNING:
        case MODE_STOPPED:
        case MODE_CONN_SETUP:
        case MODE_CONN_RUNNING:
        case MODE_CONN_STOPPED:
            break;
    }
    return false;
}

/* ---- events ------------------------------------------------------------------------------ */

static bool scan_event(const akn_event_t *e)
{
    if (e->type == AKN_EVT_SYSTEM &&
        (e->system.id == AKN_SYS_DIAG_SAMPLE || e->system.id == AKN_SYS_BLE)) {
        devices_refresh();
        invalidate_all();
        return true;
    }
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    bool press_or_repeat = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    akn_key_t key = (akn_key_t)e->key.key;
    if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
        if (!press_or_repeat) {
            return true;
        }
        size_t total = list_entry_count();
        size_t sel = s_list_sel;
        if (key == AKN_KEY_DOWN) {
            sel = (sel + 1u) % total;
        } else {
            sel = (sel + total - 1u) % total;
        }
        list_select(sel);
        return true;
    }
    if (key == AKN_KEY_OK) {
        if (e->key.action != AKN_KEY_SHORT) {
            return true;
        }
        if (s_list_sel < list_device_count()) {
            open_detail();
        } else {
            open_spam_setup();
        }
        return true;
    }
    if (key == AKN_KEY_BACK) {
        if (e->key.action != AKN_KEY_SHORT) {
            return true;
        }
        return false; /* SCAN: akn_ui pops the app (on_stop stops scan/TX) */
    }
    return true;
}

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        if (s_mode == MODE_RUNNING) {
            step_run();
            return true;
        }
        if (s_mode == MODE_CONN_RUNNING) {
            step_conn();
            return true;
        }
        if (s_gatt_active) {
            gatt_poll((uint32_t)(akn_hal_now_us() / 1000u));
            return true;
        }
        return false;
    }
    if (s_mode == MODE_SCAN) {
        return scan_event(e);
    }
    if (s_mode >= MODE_GATT_CONNECTING && s_mode <= MODE_GATT_DISCONNECTED) {
        return gatt_event(e);
    }
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    bool press_or_repeat = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    akn_key_t key = (akn_key_t)e->key.key;

    if (s_mode == MODE_DETAIL) {
        if (e->key.action == AKN_KEY_SHORT && key == AKN_KEY_OK) {
            ask_gatt_connect();
        } else if (e->key.action == AKN_KEY_SHORT && key == AKN_KEY_RIGHT) {
            open_conn_setup();
        } else if (e->key.action == AKN_KEY_SHORT && key == AKN_KEY_BACK) {
            s_mode = MODE_SCAN;
            devices_refresh();
            invalidate_all();
        }
        return true;
    }
    if (s_mode == MODE_CONN_SETUP) {
        if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
            if (press_or_repeat) {
                if (key == AKN_KEY_DOWN) {
                    s_conn_row = (s_conn_row + 1u) % CONN_ROW_COUNT;
                } else {
                    s_conn_row = (s_conn_row + CONN_ROW_COUNT - 1u) % CONN_ROW_COUNT;
                }
                invalidate_all();
                akn_buzzer_click();
            }
            return true;
        }
        if (key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) {
            if (press_or_repeat) {
                if (conn_row_adjust(s_conn_row, key == AKN_KEY_RIGHT ? 1 : -1)) {
                    invalidate_all();
                    akn_buzzer_click();
                } else {
                    akn_buzzer_reject();
                }
            }
            return true;
        }
        if (key == AKN_KEY_OK) {
            if (e->key.action == AKN_KEY_SHORT) {
                if (s_conn_row == CONN_ROW_START) {
                    conn_ask_start();
                } else if (conn_row_adjust(s_conn_row, 1)) {
                    invalidate_all();
                    akn_buzzer_click();
                } else {
                    akn_buzzer_reject();
                }
            }
            return true;
        }
        if (key == AKN_KEY_BACK) {
            if (e->key.action == AKN_KEY_SHORT) {
                s_mode = MODE_DETAIL;
                invalidate_all();
            }
            return true;
        }
        return true;
    }
    if (s_mode == MODE_CONN_RUNNING) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            conn_stop_user();
        }
        return true; /* every key is the run's while attempting */
    }
    if (s_mode == MODE_CONN_STOPPED) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            s_mode = MODE_SCAN;
            devices_refresh();
            invalidate_all();
        }
        return true;
    }
    if (s_mode == MODE_RUNNING) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            stop_user();
        }
        return true; /* every key is the run's while transmitting */
    }
    if (s_mode == MODE_STOPPED) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            s_mode = MODE_SCAN;
            devices_refresh();
            invalidate_all();
        }
        return true;
    }
    if (s_mode == MODE_SPAM_SETUP) {
        if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
            if (press_or_repeat) {
                setup_move(key == AKN_KEY_DOWN ? 1 : -1);
            }
            return true;
        }
        if (key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) {
            if (press_or_repeat) {
                int dir = key == AKN_KEY_RIGHT ? 1 : -1;
                if (row_adjust(s_setup_row, dir)) {
                    invalidate_all();
                    akn_buzzer_click();
                } else {
                    akn_buzzer_reject();
                }
            }
            return true;
        }
        if (key == AKN_KEY_OK) {
            if (e->key.action == AKN_KEY_SHORT) {
                setup_activate();
            }
            return true;
        }
        if (key == AKN_KEY_BACK) {
            if (e->key.action == AKN_KEY_SHORT) {
                s_mode = MODE_SCAN;
                devices_refresh();
                invalidate_all();
            }
            return true;
        }
        return true;
    }
    return false;
}

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    switch (s_mode) {
        case MODE_SCAN:
            list_render(self, s);
            break;
        case MODE_DETAIL:
            detail_render(self, s);
            break;
        case MODE_SPAM_SETUP:
            setup_render(self, s);
            break;
        case MODE_RUNNING:
            running_render(self, s);
            break;
        case MODE_STOPPED:
            stopped_render(self, s);
            break;
        case MODE_GATT_CONNECTING:
            gatt_progress_render(self, s, false);
            break;
        case MODE_GATT_DISCOVERING:
            gatt_progress_render(self, s, true);
            break;
        case MODE_GATT_SERVICES:
            gatt_services_render(self, s);
            break;
        case MODE_GATT_CHARS:
            gatt_chars_render(self, s);
            break;
        case MODE_GATT_CHAR:
            gatt_char_render(self, s);
            break;
        case MODE_GATT_DISCONNECTED:
            gatt_disconnected_render(self, s);
            break;
        case MODE_CONN_SETUP:
            conn_setup_render(self, s);
            break;
        case MODE_CONN_RUNNING:
            conn_running_render(self, s);
            break;
        case MODE_CONN_STOPPED:
            conn_stopped_render(self, s);
            break;
    }
}

/* ---- app lifecycle ----------------------------------------------------------------------- */

static akn_err_t app_on_start(void **state)
{
    (void)state;
    memset(&s_ble, 0, sizeof s_ble);
    memset(&s_detail, 0, sizeof s_detail);
    memset(&s_pending_cfg, 0, sizeof s_pending_cfg);
    memset(&s_gatt_target, 0, sizeof s_gatt_target);
    memset(&s_gatt_model, 0, sizeof s_gatt_model);
    akn_gatt_ctrl_init(&s_gatt);
    s_detail_index = 0u;
    s_gatt_active = false;
    s_gatt_read_waiting = false;
    s_gatt_read_done = false;
    s_gatt_read_ok = false;
    s_gatt_read_handle = 0u;
    s_gatt_read_len = 0u;
    s_gatt_read_seq_seen = 0u;
    s_gatt_svc_sel = 0u;
    s_gatt_svc_top = 0u;
    s_gatt_svc_index = 0u;
    s_gatt_chr_sel = 0u;
    s_gatt_chr_top = 0u;
    ble_spam_ctrl_init(&s_ctrl);
    memset(&s_conn_target, 0, sizeof s_conn_target);
    memset(&s_conn_pending, 0, sizeof s_conn_pending);
    conn_flood_ctrl_init(&s_conn);
    s_conn_running = false;
    s_conn_seq_seen = 0u;
    s_conn_row = CONN_ROW_INTERVAL;
    s_conn_interval_sel = CONN_INTERVAL_DEFAULT;
    s_conn_timeout_sel = CONN_TIMEOUT_DEFAULT;
    s_conn_duration_sel = CONN_DURATION_DEFAULT;
    s_conn_attempts_sel = CONN_ATTEMPTS_DEFAULT;
    s_screen = (akn_screen_t){
        .name = "BLE Scanner/Spam",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    s_mode = MODE_SCAN;
    s_running = false;
    s_ble_started = false;
    s_list_sel = 0u;
    s_list_top = 0u;
    s_mode_sel = 0u;
    s_preset_sel = 0u;
    s_interval_sel = INTERVAL_DEFAULT;
    s_duration_sel = DURATION_DEFAULT;
    s_burst_sel = BURST_DEFAULT;
    s_setup_row = ROW_MODE;

    akn_diag_log_memory("ble-open");
    s_ble_started = akn_ble_start() == AKN_OK;
    if (s_ble_started) {
        akn_err_t err = ble_spam_ctrl_scan_begin(&s_ctrl);
        if (err != AKN_OK) {
            AKN_LOGW("ble", "scan ownership refused: %s", akn_err_str(err));
        }
    }
    devices_refresh();
    AKN_LOGI("ble", "open devices=%u scan=%s", (unsigned)list_device_count(),
             s_ble_started ? "on" : "off");
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    if (s_conn_running || s_conn.state == CONN_FLOOD_STATE_RUNNING) {
        (void)conn_flood_ctrl_stop_user(&s_conn, akn_hal_now_us());
        akn_ble_gatt_port_conn_cancel();
        s_conn_running = false;
        AKN_LOGI("ble", "conn stop reason=%s attempts=%lu connected=%lu errors=%lu elapsed=%lu "
                        "remaining=%lu",
                 conn_flood_stop_reason_str(s_conn.stop_reason),
                 (unsigned long)s_conn.attempts, (unsigned long)s_conn.connected,
                 (unsigned long)s_conn.errors, (unsigned long)s_conn.elapsed_ms,
                 (unsigned long)s_conn.remaining_ms);
    }
    if (s_gatt_active) {
        akn_ble_gatt_port_cancel();
        ble_spam_ctrl_connect_end(&s_ctrl);
        s_gatt_active = false;
        AKN_LOGI("ble", "gatt disconnect reason=user");
    }
    if (s_running) {
        (void)ble_spam_ctrl_stop_user(&s_ctrl, akn_hal_now_us());
        s_running = false;
        AKN_LOGI("ble", "stop reason=%s sent=%lu elapsed=%lu remaining=%lu",
                 ble_spam_stop_reason_str(s_ctrl.stop_reason), (unsigned long)s_ctrl.adv_sent,
                 (unsigned long)s_ctrl.elapsed_ms, (unsigned long)s_ctrl.remaining_ms);
    }
    ble_tick_stop();
    akn_ble_attack_adv_stop();
    ble_spam_ctrl_scan_end(&s_ctrl);
    if (s_ble_started) {
        akn_ble_stop();
        s_ble_started = false;
    }
    akn_diag_log_memory("ble-close");
    AKN_LOGI("ble", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_ble = {
    .id = "ble",
    .title = "BLE: Scanner/Spam",
    .category = "Bluetooth",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0, /* always available on the ESP32-S3 (ADR-0030) */
};
