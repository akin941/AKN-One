/*
 * app_node.c — Node: Link (TASKS.md AKN-0030, ADR-0077; V2 helper node
 * protocol docs/node-protocol.md). ESP-NOW client for the ESP32-C3 helper
 * node:
 *   warning (authorised lab only + ESP-NOW is unencrypted) -> open the link
 *   (single radio: Node link owns the Wi-Fi radio) -> Discover nodes
 *   (broadcast PING, 3 s window, node list with node_id + MAC + uptime) ->
 *   select a node -> command menu:
 *     Ping (PONG uptime), Status (uptime/channel/tx ok/err/last error),
 *     Scan APs (chunk assembly, AP list SSID/channel/RSSI/BSSID),
 *     Deauth (broadcast or unicast BSSID/client, channel, 100..3000 ms,
 *       confirmation summary, "waiting for node...", DEAUTH_DONE counters),
 *     Beacon spam (channel, 1 SSID, 20..1000 ms interval, 5..60 s duration,
 *       confirmation, "node will auto-stop at 60 s", elapsed/status, Stop),
 *     BLE scan (v2 passive scan, 3 s request / 6 s window, device list with
 *       name/address/RSSI, detail via ble_adv fields; no names in logs),
 *     BLE adv spam (mode, channel, 100..1000 ms interval, 5..60 s duration,
 *       confirmation "authorised lab only" + "node will auto-stop at 60 s",
 *       elapsed/status, Stop).
 * Every command shows its result or timeout; BACK stops/cancels and leaving
 * the app closes the port (a running deauth/beacon keeps running on the node
 * to its own bound: "node keeps running; radio released"). Logs carry numbers
 * and state labels only — never an SSID or MAC.
 */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "akn_app.h"
#include "akn_buzzer.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_node_link_port.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ble_adv.h"
#include "gfx_font.h"
#include "node_link.h"
#include "node_pmkid_save.h"
#include "node_tick.h"
#include "ui_dialog.h"

#define LINK_CHANNEL_DEFAULT    1u
#define DEAUTH_CHANNEL_DEFAULT  6u
#define DEAUTH_BSSID_DEFAULT    "00:11:22:33:44:55"
#define DEAUTH_CLIENT_DEFAULT   "02:00:00:00:00:01"
#define BEACON_CHANNEL_DEFAULT  6u
#define BEACON_SSID_DEFAULT     "AKN-Lab"
#define EDIT_MAC_MAX            17u
#define EDIT_SSID_MAX           NODE_PROTO_SSID_MAX
#define LIST_AP_VISIBLE         4u
#define LIST_BLE_VISIBLE        4u
#define BLE_MODE_DEFAULT        0u
#define BLE_CHANNEL_SEL_DEFAULT 0u /* all */
#define BLE_INTERVAL_SEL_DEFAULT 1u /* 250 ms */
#define BLE_DURATION_SEL_DEFAULT 1u /* 10 s */
#define PMKID_CHANNEL_DEFAULT   6u
#define PMKID_DURATION_SEL_DEFAULT 1u /* 10 s */
#define PMKID_VISIBLE_FINDINGS  3u
#define NFC_TIMEOUT_S_DEFAULT   2u
#define IR_CAPTURE_DURATION_S_DEFAULT 2u
#define IR_REPEATS_DEFAULT      1u
#define CMD_COUNT               11u
#define ALPHA_SSID "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_."
#define ALPHA_MAC  "0123456789abcdef:"

typedef enum {
    MODE_WARN = 0,
    MODE_HOME,
    MODE_DISCOVERING,
    MODE_CMD,
    MODE_RUNNING,
    MODE_RESULT,
    MODE_SCAN,
    MODE_DEAUTH_SETUP,
    MODE_BEACON_SETUP,
    MODE_BLE_SCAN,
    MODE_BLE_DETAIL,
    MODE_BLE_SETUP,
    MODE_PMKID_SETUP,
    MODE_PMKID_RESULT,
    MODE_PMKID_SAVED,
    MODE_IR_SEND_SETUP,
    MODE_EDIT,
} app_mode_t;

typedef enum {
    OP_NONE = 0,
    OP_DISCOVER,
    OP_PING,
    OP_STATUS,
    OP_SCAN,
    OP_DEAUTH,
    OP_BEACON,
    OP_BLE_SCAN,
    OP_BLE_ADV,
    OP_PMKID,
    OP_NFC,
    OP_IR_CAPTURE,
    OP_IR_SEND,
} op_kind_t;

typedef enum {
    ROW_D_TARGET = 0,
    ROW_D_BSSID,
    ROW_D_CLIENT,
    ROW_D_CHANNEL,
    ROW_D_DURATION,
    ROW_D_START,
    ROW_D_COUNT,
} deauth_row_t;

typedef enum {
    ROW_B_CHANNEL = 0,
    ROW_B_SSID,
    ROW_B_INTERVAL,
    ROW_B_DURATION,
    ROW_B_START,
    ROW_B_COUNT,
} beacon_row_t;

typedef enum {
    ROW_L_MODE = 0,
    ROW_L_CHANNEL,
    ROW_L_INTERVAL,
    ROW_L_DURATION,
    ROW_L_START,
    ROW_L_COUNT,
} ble_row_t;

typedef enum {
    ROW_P_CHANNEL = 0,
    ROW_P_DURATION,
    ROW_P_START,
    ROW_P_COUNT,
} pmkid_row_t;

typedef enum {
    ROW_S_REPEATS = 0,
    ROW_S_START,
    ROW_S_COUNT,
} ir_send_row_t;

typedef enum {
    EDIT_NONE = 0,
    EDIT_BSSID,
    EDIT_CLIENT,
    EDIT_SSID,
} edit_field_t;

static const uint16_t k_deauth_durations_ms[] = {100u, 500u, 1000u, 2000u, 3000u};
static const uint16_t k_beacon_intervals_ms[] = {20u, 100u, 500u, 1000u};
static const uint16_t k_beacon_durations_s[] = {5u, 10u, 30u, 60u};
static const char *const k_ble_mode_labels[] = {"ADV flood", "UUID spam", "Name spoof",
                                                "iBeacon", "Eddystone"};
static const uint8_t k_ble_adv_modes[] = {NODE_BLE_ADV_FLOOD, NODE_BLE_ADV_UUID_SPAM,
                                          NODE_BLE_ADV_NAME_SPOOF, NODE_BLE_ADV_IBEACON,
                                          NODE_BLE_ADV_EDDYSTONE};
static const uint8_t k_ble_channels[] = {0u, 37u, 38u, 39u};
static const uint16_t k_ble_intervals_ms[] = {100u, 250u, 500u, 1000u};
static const uint8_t k_ble_durations_s[] = {5u, 10u, 30u, 60u};
static const uint8_t k_pmkid_durations_s[] = {5u, 10u, 30u, 60u};
#define DEAUTH_DURATION_DEFAULT 1u /* 500 ms */
#define BEACON_INTERVAL_DEFAULT 1u /* 100 ms */
#define BEACON_DURATION_DEFAULT 2u /* 30 s */
#define DEAUTH_DONE_LINES       4u
#define RESULT_LINES            6u

static akn_screen_t s_screen;
static app_mode_t s_mode;
static app_mode_t s_edit_origin;
static EXT_RAM_BSS_ATTR node_link_t s_link; /* ~27 kB: findings lines in PSRAM (ADR-0031) */
static bool s_port_open;
static bool s_tick_started;
static op_kind_t s_op;

static size_t s_home_sel;
static size_t s_cmd_sel;
static size_t s_scan_sel;
static size_t s_scan_top;
static uint16_t s_node_id;

static size_t s_setup_row;
static bool s_deauth_broadcast = true;
static char s_bssid[EDIT_MAC_MAX + 1u] = DEAUTH_BSSID_DEFAULT;
static char s_client[EDIT_MAC_MAX + 1u] = DEAUTH_CLIENT_DEFAULT;
static uint8_t s_deauth_channel = DEAUTH_CHANNEL_DEFAULT;
static size_t s_deauth_dur_sel = DEAUTH_DURATION_DEFAULT;
static char s_ssid[EDIT_SSID_MAX + 1u] = BEACON_SSID_DEFAULT;
static uint8_t s_ssid_len = 8u;
static uint8_t s_beacon_channel = BEACON_CHANNEL_DEFAULT;
static size_t s_beacon_int_sel = BEACON_INTERVAL_DEFAULT;
static size_t s_beacon_dur_sel = BEACON_DURATION_DEFAULT;
static node_link_deauth_cfg_t s_pending_deauth;
static node_link_deauth_cfg_t s_last_deauth_cfg;
static node_link_beacon_cfg_t s_pending_beacon;
static node_link_beacon_cfg_t s_last_beacon_cfg;
static size_t s_ble_sel;
static size_t s_ble_top;
static size_t s_ble_mode_sel = BLE_MODE_DEFAULT;
static size_t s_ble_ch_sel = BLE_CHANNEL_SEL_DEFAULT;
static size_t s_ble_int_sel = BLE_INTERVAL_SEL_DEFAULT;
static size_t s_ble_dur_sel = BLE_DURATION_SEL_DEFAULT;
static node_link_ble_adv_cfg_t s_pending_ble_adv;
static node_link_ble_adv_cfg_t s_last_ble_adv_cfg;
static uint8_t s_pmkid_channel = PMKID_CHANNEL_DEFAULT;
static size_t s_pmkid_dur_sel = PMKID_DURATION_SEL_DEFAULT;
static node_link_pmkid_cfg_t s_pending_pmkid;
static node_link_pmkid_cfg_t s_last_pmkid_cfg;
static bool s_pmkid_tuned;
static size_t s_pmkid_top;
static EXT_RAM_BSS_ATTR char s_pmkid_saved_path[NODE_PMKID_SAVE_PATH_MAX];
static uint32_t s_pmkid_saved_count;
static node_ir_capture_result_t s_last_ir_capture;
static bool s_has_ir_capture;
static size_t s_ir_repeat_sel;
static node_link_ir_send_cfg_t s_pending_ir_send;
static node_link_ir_send_cfg_t s_last_ir_send_cfg;

static char s_edit_buf[EDIT_SSID_MAX + 1u];
static uint8_t s_edit_len;
static uint8_t s_edit_cursor;
static uint8_t s_edit_max;
static edit_field_t s_edit_field;

static EXT_RAM_BSS_ATTR char s_res_lines[RESULT_LINES][48];
static size_t s_res_count;
static uint16_t s_res_color;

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

static int16_t text_cols(void)
{
    return akn_ui_text_cols(gfx_font_mono10.w, false);
}

static void draw_line(gfx_surface_t *s, int16_t y, const char *text, uint16_t fg, uint16_t bg)
{
    char line[64];
    (void)snprintf(line, sizeof line, "%s", text);
    fit_ascii(line, text_cols());
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y, line, fg, bg, false);
}

static void sanitize_ssid(const uint8_t *ssid, uint8_t len, char *out, size_t n)
{
    if (len == 0u) {
        (void)snprintf(out, n, "(hidden)");
        return;
    }
    size_t o = 0u;
    for (uint8_t i = 0u; i < len && o + 1u < n; i++) {
        uint8_t c = ssid[i];
        out[o++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '.';
    }
    out[o] = '\0';
}

static void ble_chan_str(uint8_t channel, char *out, size_t n)
{
    if (channel == 0u) {
        (void)snprintf(out, n, "all");
    } else {
        (void)snprintf(out, n, "%u", (unsigned)channel);
    }
}

static const char *ble_mode_label(uint8_t mode)
{
    if (mode >= 1u && mode <= 5u) {
        return k_ble_mode_labels[mode - 1u];
    }
    return "?";
}

static void ble_dev_name(const node_ble_device_t *d, char *out, size_t n)
{
    ble_adv_t adv;
    if (ble_adv_parse_ad(d->adv, (size_t)d->adv_len, &adv) == AKN_OK && adv.name != NULL &&
        adv.name_len > 0u) {
        size_t o = 0u;
        for (uint8_t i = 0u; i < adv.name_len && o + 1u < n; i++) {
            uint8_t c = adv.name[i];
            out[o++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '.';
        }
        out[o] = '\0';
    } else {
        (void)snprintf(out, n, "(no name)");
    }
}

static bool hex_val(char c, uint8_t *out)
{
    if (c >= '0' && c <= '9') {
        *out = (uint8_t)(c - '0');
        return true;
    }
    if (c >= 'a' && c <= 'f') {
        *out = (uint8_t)(10 + (c - 'a'));
        return true;
    }
    if (c >= 'A' && c <= 'F') {
        *out = (uint8_t)(10 + (c - 'A'));
        return true;
    }
    return false;
}

static bool parse_hex_mac(const char *text, uint8_t out[6])
{
    if (text == NULL || strlen(text) != 17u) {
        return false;
    }
    for (size_t i = 0u; i < 6u; i++) {
        uint8_t hi = 0u;
        uint8_t lo = 0u;
        if (!hex_val(text[i * 3u], &hi) || !hex_val(text[i * 3u + 1u], &lo)) {
            return false;
        }
        if (i < 5u && text[i * 3u + 2u] != ':') {
            return false;
        }
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static size_t node_total(void)
{
    size_t n = 0u;
    for (size_t i = 0u; i < NODE_LINK_MAX_NODES; i++) {
        if (s_link.nodes[i].used) {
            n++;
        }
    }
    return n;
}

static const node_link_node_t *node_by_index(size_t index)
{
    size_t n = 0u;
    for (size_t i = 0u; i < NODE_LINK_MAX_NODES; i++) {
        if (s_link.nodes[i].used) {
            if (n == index) {
                return &s_link.nodes[i];
            }
            n++;
        }
    }
    return NULL;
}

static size_t node_index_of(uint16_t id)
{
    for (size_t i = 0u; i < node_total(); i++) {
        const node_link_node_t *n = node_by_index(i);
        if (n != NULL && n->node_id == id) {
            return i;
        }
    }
    return 0u;
}

static void res_begin(uint16_t color)
{
    s_res_count = 0u;
    s_res_color = color;
}

static void res_add(const char *fmt, ...)
{
    if (s_res_count >= RESULT_LINES) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(s_res_lines[s_res_count], sizeof s_res_lines[0], fmt, ap);
    va_end(ap);
    s_res_count++;
}

static const char *deauth_reason_str(uint8_t reason)
{
    switch (reason) {
        case (uint8_t)NODE_DEAUTH_DONE_COMPLETED:
            return "completed";
        case (uint8_t)NODE_DEAUTH_DONE_ERROR:
            return "error";
        case (uint8_t)NODE_DEAUTH_DONE_ABORTED:
            return "aborted";
        default:
            return "unknown";
    }
}

/* ---- warning screen ---------------------------------------------------------------------- */

static void warn_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    static const char *const k_lines[8] = {
        "ESP-NOW helper node link",
        "authorised lab only",
        "ESP-NOW is unencrypted",
        "Single radio: node link owns",
        "the Wi-Fi radio while open.",
        "Owned lab devices only.",
        "OK: accept  BACK: exit",
        "",
    };
    int16_t y = (int16_t)(c.y + 4);
    for (size_t i = 0u; i < 7u; i++) {
        uint16_t fg = i == 1u ? AKN_THEME_ACTIVE
                              : (i == 6u ? AKN_THEME_ACCENT : AKN_THEME_FG);
        draw_line(s, y, k_lines[i], fg, AKN_THEME_BG);
        y = (int16_t)(y + 14);
    }
    (void)c;
}

/* ---- editor ------------------------------------------------------------------------------ */

static const char *edit_alphabet(edit_field_t f)
{
    return f == EDIT_SSID ? ALPHA_SSID : ALPHA_MAC;
}

static char *edit_buf_for(edit_field_t f, size_t *cap)
{
    switch (f) {
        case EDIT_BSSID:
            *cap = EDIT_MAC_MAX;
            return s_bssid;
        case EDIT_CLIENT:
            *cap = EDIT_MAC_MAX;
            return s_client;
        case EDIT_SSID:
            *cap = EDIT_SSID_MAX;
            return s_ssid;
        case EDIT_NONE:
            break;
    }
    *cap = 0u;
    return s_ssid;
}

static const char *edit_title(edit_field_t f)
{
    switch (f) {
        case EDIT_BSSID:
            return "BSSID hex";
        case EDIT_CLIENT:
            return "Client MAC";
        case EDIT_SSID:
            return "SSID (1-32)";
        case EDIT_NONE:
            break;
    }
    return "";
}

static const char *edit_token(edit_field_t f)
{
    switch (f) {
        case EDIT_BSSID:
            return "bssid";
        case EDIT_CLIENT:
            return "client";
        case EDIT_SSID:
            return "ssid";
        case EDIT_NONE:
            break;
    }
    return "field";
}

static void editor_open(edit_field_t field)
{
    size_t cap = 0u;
    char *buf = edit_buf_for(field, &cap);
    size_t len = strlen(buf);
    if (len > cap) {
        len = cap;
    }
    if (len >= sizeof s_edit_buf) {
        len = sizeof s_edit_buf - 1u;
    }
    memcpy(s_edit_buf, buf, len);
    s_edit_buf[len] = '\0';
    s_edit_len = (uint8_t)len;
    s_edit_cursor = (uint8_t)len;
    s_edit_max = (uint8_t)(cap < sizeof s_edit_buf - 1u ? cap : sizeof s_edit_buf - 1u);
    s_edit_field = field;
    s_edit_origin = s_mode;
    s_mode = MODE_EDIT;
    AKN_LOGI("node", "edit %s", edit_token(field));
    invalidate_all();
}

static int alphabet_index(const char *alpha, char c)
{
    size_t n = strlen(alpha);
    for (size_t i = 0u; i < n; i++) {
        if (alpha[i] == c) {
            return (int)i;
        }
    }
    return -1;
}

static bool editor_adjust(int dir)
{
    const char *alpha = edit_alphabet(s_edit_field);
    size_t alen = strlen(alpha);
    if (s_edit_cursor < s_edit_len) {
        int idx = alphabet_index(alpha, s_edit_buf[s_edit_cursor]);
        size_t base = idx < 0 ? 0u : (size_t)idx;
        size_t next = dir > 0 ? (base + 1u) % alen : (base + alen - 1u) % alen;
        s_edit_buf[s_edit_cursor] = alpha[next];
        return true;
    }
    if (s_edit_len >= s_edit_max) {
        return false;
    }
    s_edit_buf[s_edit_len++] = alpha[0];
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = (uint8_t)(s_edit_len - 1u);
    return true;
}

static bool editor_ok(void)
{
    if (s_edit_cursor < s_edit_len) {
        memmove(&s_edit_buf[s_edit_cursor], &s_edit_buf[s_edit_cursor + 1u],
                (size_t)(s_edit_len - s_edit_cursor - 1u));
        s_edit_len--;
        s_edit_buf[s_edit_len] = '\0';
        if (s_edit_cursor > s_edit_len) {
            s_edit_cursor = s_edit_len;
        }
        return true;
    }
    if (s_edit_len >= s_edit_max) {
        return false;
    }
    const char *alpha = edit_alphabet(s_edit_field);
    s_edit_buf[s_edit_len++] = alpha[0];
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = (uint8_t)(s_edit_len - 1u);
    return true;
}

static void editor_display(char *out, size_t n)
{
    size_t start = s_edit_cursor > 10u ? (size_t)s_edit_cursor - 10u : 0u;
    size_t stop = start + 16u;
    if (stop > s_edit_len) {
        stop = s_edit_len;
    }
    size_t o = 0u;
    for (size_t i = start; i < stop && o + 4u < n; i++) {
        char c = s_edit_buf[i];
        if (c < 0x20 || c > 0x7E) {
            c = '.';
        }
        if (i == s_edit_cursor) {
            out[o++] = '[';
            out[o++] = c;
            out[o++] = ']';
        } else {
            out[o++] = c;
        }
    }
    if (s_edit_cursor == s_edit_len && o + 4u < n) {
        out[o++] = '[';
        out[o++] = '_';
        out[o++] = ']';
    }
    out[o] = '\0';
}

static void editor_finish(void)
{
    s_edit_buf[s_edit_len] = '\0';
    size_t cap = 0u;
    char *buf = edit_buf_for(s_edit_field, &cap);
    size_t len = s_edit_len;
    if (len > cap) {
        len = cap;
    }
    memcpy(buf, s_edit_buf, len);
    buf[len] = '\0';
    if (s_edit_field == EDIT_SSID) {
        s_ssid_len = (uint8_t)len;
    }
    AKN_LOGI("node", "%s len=%u", edit_token(s_edit_field), (unsigned)len);
    s_mode = s_edit_origin;
    s_edit_field = EDIT_NONE;
    invalidate_all();
    akn_buzzer_click();
}

static void editor_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[64];
    char disp[64];
    (void)snprintf(line, sizeof line, "%s", edit_title(s_edit_field));
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    editor_display(disp, sizeof disp);
    draw_line(s, y, disp, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 16);
    (void)snprintf(line, sizeof line, "len %u/%u", (unsigned)s_edit_len, (unsigned)s_edit_max);
    draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 16);
    draw_line(s, y, "L/R move U/D char", AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    draw_line(s, y, "OK add/del", AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    draw_line(s, y, "BACK save", AKN_THEME_FG, AKN_THEME_BG);
}

/* ---- home / node list -------------------------------------------------------------------- */

static void home_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    draw_line(s, y, "Node Link", AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    size_t total = node_total();
    char line[48];
    for (size_t row = 0u; row < 1u + total; row++) {
        bool sel = row == s_home_sel;
        uint16_t fg = sel ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        uint16_t bg = sel ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        if (row == 0u) {
            draw_line(s, y, "Discover nodes", fg, bg);
        } else {
            const node_link_node_t *n = node_by_index(row - 1u);
            if (n == NULL) {
                break;
            }
            if (n->has_uptime) {
                (void)snprintf(line, sizeof line, "N%u %02x:%02x:%02x:%02x:%02x:%02x up%lus",
                               (unsigned)n->node_id, n->mac[0], n->mac[1], n->mac[2], n->mac[3],
                               n->mac[4], n->mac[5], (unsigned long)(n->uptime_ms / 1000u));
            } else {
                (void)snprintf(line, sizeof line, "N%u %02x:%02x:%02x:%02x:%02x:%02x",
                               (unsigned)n->node_id, n->mac[0], n->mac[1], n->mac[2], n->mac[3],
                               n->mac[4], n->mac[5]);
            }
            draw_line(s, y, line, fg, bg);
        }
        y = (int16_t)(y + 14);
    }
    if (total == 0u) {
        y = (int16_t)(y + 2);
        draw_line(s, y, "No nodes yet", AKN_THEME_FG, AKN_THEME_BG);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK select  BACK exit",
              AKN_THEME_FG, AKN_THEME_BG);
}

static void discovering_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    draw_line(s, y, "Discovering nodes", AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    (void)snprintf(line, sizeof line, "window %u ms", (unsigned)s_link.window_ms);
    draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "found %u", (unsigned)node_total());
    draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    draw_line(s, y, "broadcast PING", AKN_THEME_FG, AKN_THEME_BG);
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "BACK: cancel", AKN_THEME_FG,
              AKN_THEME_BG);
}

static void pmkid_counts(uint8_t *pmkid_n, uint8_t *hs_n);

/* ---- command menu ------------------------------------------------------------------------ */

static const char *const k_cmd_labels[CMD_COUNT] = {
    "Ping",         "Status",    "Scan APs",     "Deauth",
    "Beacon spam",  "BLE scan",  "BLE adv spam", "PMKID capture",
    "NFC read",     "IR capture", "IR send"};

static const char *ir_proto_label(uint8_t protocol)
{
    switch (protocol) {
        case NODE_PROTO_IR_PROTO_NEC:
            return "NEC";
        case NODE_PROTO_IR_PROTO_NECX:
            return "NECX";
        case NODE_PROTO_IR_PROTO_RC5:
            return "RC5";
        case NODE_PROTO_IR_PROTO_RC6:
            return "RC6";
        case NODE_PROTO_IR_PROTO_SIRC12:
            return "SIRC12";
        case NODE_PROTO_IR_PROTO_SIRC15:
            return "SIRC15";
        case NODE_PROTO_IR_PROTO_SIRC20:
            return "SIRC20";
        default:
            return "RAW";
    }
}

static void nfc_uid_text(const node_nfc_tag_t *tag, char *out, size_t n)
{
    size_t pos = 0u;
    out[0] = '\0';
    for (size_t i = 0u; i < (size_t)tag->uid_len && pos + 4u < n; i++) {
        if (i > 0u) {
            out[pos++] = ':';
        }
        int w = snprintf(&out[pos], n - pos, "%02x", (unsigned)tag->uid[i]);
        if (w < 0) {
            break;
        }
        pos += (size_t)w;
    }
    out[pos < n ? pos : n - 1u] = '\0';
}

static void cmd_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    const node_link_node_t *n = node_link_find(&s_link, s_node_id);
    if (n != NULL && n->has_uptime) {
        (void)snprintf(line, sizeof line, "Node %u  up%lus", (unsigned)s_node_id,
                       (unsigned long)(n->uptime_ms / 1000u));
    } else {
        (void)snprintf(line, sizeof line, "Node %u", (unsigned)s_node_id);
    }
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    for (size_t i = 0u; i < CMD_COUNT; i++) {
        bool sel = i == s_cmd_sel;
        draw_line(s, y, k_cmd_labels[i], sel ? AKN_THEME_SEL_FG : AKN_THEME_FG,
                  sel ? AKN_THEME_SEL_BG : AKN_THEME_BG);
        y = (int16_t)(y + 14);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK run  BACK nodes",
              AKN_THEME_FG, AKN_THEME_BG);
}

/* ---- running ----------------------------------------------------------------------------- */

static void running_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    char title[48];
    switch (s_op) {
        case OP_PING:
            (void)snprintf(title, sizeof title, "Ping node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 14), "waiting for PONG...", AKN_THEME_FG, AKN_THEME_BG);
            break;
        case OP_STATUS:
            (void)snprintf(title, sizeof title, "Status node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 14), "waiting for reply...", AKN_THEME_FG, AKN_THEME_BG);
            break;
        case OP_SCAN:
            draw_line(s, y, "Scanning APs", AKN_THEME_ACCENT, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 14), "waiting for chunks...", AKN_THEME_FG, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 26), "window 5 s", AKN_THEME_FG, AKN_THEME_BG);
            break;
        case OP_BLE_SCAN:
            draw_line(s, y, "BLE scan", AKN_THEME_ACCENT, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 14), "waiting for chunks...", AKN_THEME_FG, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 26), "passive 3 s window 6 s", AKN_THEME_FG, AKN_THEME_BG);
            break;
        case OP_BLE_ADV:
            (void)snprintf(title, sizeof title, "BLE adv node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            if (s_link.state == NODE_LINK_STATE_BLE_ADV_STOP) {
                draw_line(s, (int16_t)(y + 14), "Stopping adv...", AKN_THEME_ACTIVE,
                          AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 26), "waiting for ACK", AKN_THEME_FG, AKN_THEME_BG);
            } else {
                char ch[8];
                ble_chan_str(s_last_ble_adv_cfg.channel, ch, sizeof ch);
                (void)snprintf(line, sizeof line, "mode %s ch=%s",
                               ble_mode_label(s_last_ble_adv_cfg.mode), ch);
                draw_line(s, (int16_t)(y + 14), line, AKN_THEME_FG, AKN_THEME_BG);
                (void)snprintf(line, sizeof line, "int=%u ms dur=%u s",
                               (unsigned)s_last_ble_adv_cfg.interval_ms,
                               (unsigned)s_last_ble_adv_cfg.duration_s);
                draw_line(s, (int16_t)(y + 26), line, AKN_THEME_FG, AKN_THEME_BG);
                uint64_t now = akn_hal_now_us();
                uint64_t elapsed = now > s_link.op_start_us ? now - s_link.op_start_us : 0u;
                (void)snprintf(line, sizeof line, "elapsed %lu s",
                               (unsigned long)(elapsed / 1000000u));
                draw_line(s, (int16_t)(y + 38), line, AKN_THEME_FG, AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 50), "auto-stop at 60 s", AKN_THEME_FG, AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 62), "OK/BACK: stop", AKN_THEME_ACTIVE, AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 74), "exit: node keeps running", AKN_THEME_FG,
                          AKN_THEME_BG);
                return;
            }
            break;
        case OP_DEAUTH:
            (void)snprintf(title, sizeof title, "Deauth node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 14), "waiting for node...", AKN_THEME_ACTIVE,
                      AKN_THEME_BG);
            (void)snprintf(line, sizeof line, "ch=%u dur=%u ms",
                           (unsigned)s_last_deauth_cfg.channel,
                           (unsigned)s_last_deauth_cfg.duration_ms);
            draw_line(s, (int16_t)(y + 26), line, AKN_THEME_FG, AKN_THEME_BG);
            break;
        case OP_BEACON:
            (void)snprintf(title, sizeof title, "Beacon node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            if (s_link.state == NODE_LINK_STATE_BEACON_STOP) {
                draw_line(s, (int16_t)(y + 14), "Stopping beacon...", AKN_THEME_ACTIVE,
                          AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 26), "waiting for ACK", AKN_THEME_FG, AKN_THEME_BG);
            } else {
                (void)snprintf(line, sizeof line, "ch=%u int=%u ms dur=%u s",
                               (unsigned)s_last_beacon_cfg.channel,
                               (unsigned)s_last_beacon_cfg.interval_ms,
                               (unsigned)(s_last_beacon_cfg.duration_ms / 1000u));
                draw_line(s, (int16_t)(y + 14), line, AKN_THEME_FG, AKN_THEME_BG);
                uint64_t now = akn_hal_now_us();
                uint64_t elapsed = now > s_link.op_start_us ? now - s_link.op_start_us : 0u;
                (void)snprintf(line, sizeof line, "elapsed %lu s",
                               (unsigned long)(elapsed / 1000000u));
                draw_line(s, (int16_t)(y + 26), line, AKN_THEME_FG, AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 38), "auto-stop at 60 s", AKN_THEME_FG, AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 50), "OK/BACK: stop", AKN_THEME_ACTIVE, AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 62), "exit: node keeps running", AKN_THEME_FG,
                          AKN_THEME_BG);
                return;
            }
            break;
        case OP_PMKID: {
            (void)snprintf(title, sizeof title, "PMKID capture node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            if (s_link.state == NODE_LINK_STATE_PMKID_STOP) {
                draw_line(s, (int16_t)(y + 14), "Stopping capture...", AKN_THEME_ACTIVE,
                          AKN_THEME_BG);
                draw_line(s, (int16_t)(y + 26), "waiting for DONE", AKN_THEME_FG, AKN_THEME_BG);
                break;
            }
            (void)snprintf(line, sizeof line, "ch=%u dur=%u s",
                           (unsigned)s_last_pmkid_cfg.channel,
                           (unsigned)s_last_pmkid_cfg.duration_s);
            draw_line(s, (int16_t)(y + 14), line, AKN_THEME_FG, AKN_THEME_BG);
            uint64_t now = akn_hal_now_us();
            uint64_t elapsed = now > s_link.op_start_us ? now - s_link.op_start_us : 0u;
            (void)snprintf(line, sizeof line, "elapsed %lu s",
                           (unsigned long)(elapsed / 1000000u));
            draw_line(s, (int16_t)(y + 26), line, AKN_THEME_FG, AKN_THEME_BG);
            uint8_t pmkid_n = 0u;
            uint8_t hs_n = 0u;
            pmkid_counts(&pmkid_n, &hs_n);
            (void)snprintf(line, sizeof line, "found pmkid %u hs %u", (unsigned)pmkid_n,
                           (unsigned)hs_n);
            draw_line(s, (int16_t)(y + 38), line, AKN_THEME_FG, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 50), "rx - eapol - (done)", AKN_THEME_FG, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 62), "BACK stops", AKN_THEME_ACTIVE, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 74), "exit: node keeps running", AKN_THEME_FG,
                      AKN_THEME_BG);
            return;
        }
        case OP_NFC:
            (void)snprintf(title, sizeof title, "NFC node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 14), "waiting for tag...", AKN_THEME_FG, AKN_THEME_BG);
            (void)snprintf(line, sizeof line, "timeout %u s", (unsigned)NFC_TIMEOUT_S_DEFAULT);
            draw_line(s, (int16_t)(y + 26), line, AKN_THEME_FG, AKN_THEME_BG);
            break;
        case OP_IR_CAPTURE:
            (void)snprintf(title, sizeof title, "IR capture node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            (void)snprintf(line, sizeof line, "listening %u s...",
                           (unsigned)IR_CAPTURE_DURATION_S_DEFAULT);
            draw_line(s, (int16_t)(y + 14), line, AKN_THEME_FG, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 26), "point remote at node", AKN_THEME_FG, AKN_THEME_BG);
            break;
        case OP_IR_SEND:
            (void)snprintf(title, sizeof title, "IR send node %u", (unsigned)s_node_id);
            draw_line(s, y, title, AKN_THEME_ACCENT, AKN_THEME_BG);
            (void)snprintf(line, sizeof line, "proto %s repeats %u",
                           ir_proto_label(s_last_ir_send_cfg.protocol),
                           (unsigned)s_last_ir_send_cfg.repeats);
            draw_line(s, (int16_t)(y + 14), line, AKN_THEME_FG, AKN_THEME_BG);
            draw_line(s, (int16_t)(y + 26), "waiting for ACK", AKN_THEME_FG, AKN_THEME_BG);
            break;
        case OP_DISCOVER:
        case OP_NONE:
            return;
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK/BACK: stop", AKN_THEME_FG,
              AKN_THEME_BG);
}

/* ---- result ------------------------------------------------------------------------------ */

static void result_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    for (size_t i = 0u; i < s_res_count; i++) {
        uint16_t fg = i == 0u ? s_res_color : AKN_THEME_FG;
        draw_line(s, y, s_res_lines[i], fg, AKN_THEME_BG);
        y = (int16_t)(y + 12);
    }
}

/* ---- scan list --------------------------------------------------------------------------- */

static void scan_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[64];
    (void)snprintf(line, sizeof line, "APs %u  chunks %u", (unsigned)s_link.scan.count,
                   (unsigned)s_link.scan.chunks_total);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    if (s_link.scan.count == 0u) {
        draw_line(s, y, "No APs found", AKN_THEME_FG, AKN_THEME_BG);
    }
    for (size_t j = 0u; j < LIST_AP_VISIBLE; j++) {
        size_t idx = s_scan_top + j;
        if (idx >= s_link.scan.count) {
            break;
        }
        const node_scan_ap_t *ap = &s_link.scan.aps[idx];
        bool sel = idx == s_scan_sel;
        uint16_t fg = sel ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        uint16_t bg = sel ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        char ssid[40];
        sanitize_ssid(ap->ssid, ap->ssid_len, ssid, sizeof ssid);
        draw_line(s, y, ssid, fg, bg);
        (void)snprintf(line, sizeof line, "ch=%u rssi=%d %02x:%02x:%02x:%02x:%02x:%02x",
                       (unsigned)ap->channel, (int)ap->rssi, ap->bssid[0], ap->bssid[1],
                       ap->bssid[2], ap->bssid[3], ap->bssid[4], ap->bssid[5]);
        draw_line(s, (int16_t)(y + 12), line, fg, bg);
        y = (int16_t)(y + 26);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK/BACK menu  U/D scroll",
              AKN_THEME_FG, AKN_THEME_BG);
}

/* ---- deauth setup ------------------------------------------------------------------------ */

static void deauth_row_text(size_t row, char *out, size_t n)
{
    switch (row) {
        case ROW_D_TARGET:
            (void)snprintf(out, n, "Target: %s", s_deauth_broadcast ? "broadcast" : "client");
            break;
        case ROW_D_BSSID:
            (void)snprintf(out, n, "BSSID: %s", s_bssid);
            break;
        case ROW_D_CLIENT:
            (void)snprintf(out, n, "Client: %s", s_deauth_broadcast ? "(broadcast)" : s_client);
            break;
        case ROW_D_CHANNEL:
            (void)snprintf(out, n, "Channel: %u", (unsigned)s_deauth_channel);
            break;
        case ROW_D_DURATION:
            (void)snprintf(out, n, "Duration: %u ms",
                           (unsigned)k_deauth_durations_ms[s_deauth_dur_sel]);
            break;
        case ROW_D_START:
            (void)snprintf(out, n, "Start deauth");
            break;
        case ROW_D_COUNT:
            out[0] = '\0';
            break;
    }
}

static void deauth_setup_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    (void)snprintf(line, sizeof line, "Deauth node %u", (unsigned)s_node_id);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    for (size_t row = 0u; row < ROW_D_COUNT; row++) {
        deauth_row_text(row, line, sizeof line);
        bool sel = row == s_setup_row;
        draw_line(s, y, line, sel ? AKN_THEME_SEL_FG : AKN_THEME_FG,
                  sel ? AKN_THEME_SEL_BG : AKN_THEME_BG);
        y = (int16_t)(y + 14);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK select  BACK menu",
              AKN_THEME_FG, AKN_THEME_BG);
}

/* ---- beacon setup ------------------------------------------------------------------------ */

static void beacon_row_text(size_t row, char *out, size_t n)
{
    switch (row) {
        case ROW_B_CHANNEL:
            (void)snprintf(out, n, "Channel: %u", (unsigned)s_beacon_channel);
            break;
        case ROW_B_SSID:
            (void)snprintf(out, n, "SSID: %s", s_ssid);
            break;
        case ROW_B_INTERVAL:
            (void)snprintf(out, n, "Interval: %u ms",
                           (unsigned)k_beacon_intervals_ms[s_beacon_int_sel]);
            break;
        case ROW_B_DURATION:
            (void)snprintf(out, n, "Duration: %u s",
                           (unsigned)k_beacon_durations_s[s_beacon_dur_sel]);
            break;
        case ROW_B_START:
            (void)snprintf(out, n, "Start beacon");
            break;
        case ROW_B_COUNT:
            out[0] = '\0';
            break;
    }
}

static void beacon_setup_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    (void)snprintf(line, sizeof line, "Beacon node %u", (unsigned)s_node_id);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    for (size_t row = 0u; row < ROW_B_COUNT; row++) {
        beacon_row_text(row, line, sizeof line);
        bool sel = row == s_setup_row;
        draw_line(s, y, line, sel ? AKN_THEME_SEL_FG : AKN_THEME_FG,
                  sel ? AKN_THEME_SEL_BG : AKN_THEME_BG);
        y = (int16_t)(y + 14);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK select  BACK menu",
              AKN_THEME_FG, AKN_THEME_BG);
}

/* ---- BLE scan and BLE adv spam (AKN-0031) ------------------------------------------------ */

static void ble_scan_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[64];
    (void)snprintf(line, sizeof line, "BLE devs %u  chunks %u", (unsigned)s_link.ble_scan.count,
                   (unsigned)s_link.ble_scan.chunks_total);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    if (s_link.ble_scan.count == 0u) {
        draw_line(s, y, "No BLE devices", AKN_THEME_FG, AKN_THEME_BG);
    }
    for (size_t j = 0u; j < LIST_BLE_VISIBLE; j++) {
        size_t idx = s_ble_top + j;
        if (idx >= s_link.ble_scan.count) {
            break;
        }
        const node_ble_device_t *d = &s_link.ble_scan.devices[idx];
        bool sel = idx == s_ble_sel;
        uint16_t fg = sel ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        uint16_t bg = sel ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        char name[40];
        ble_dev_name(d, name, sizeof name);
        draw_line(s, y, name, fg, bg);
        (void)snprintf(line, sizeof line, "%02x:%02x:%02x:%02x:%02x:%02x %d dBm", d->addr[0],
                       d->addr[1], d->addr[2], d->addr[3], d->addr[4], d->addr[5], (int)d->rssi);
        draw_line(s, (int16_t)(y + 12), line, fg, bg);
        y = (int16_t)(y + 26);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK detail  BACK menu",
              AKN_THEME_FG, AKN_THEME_BG);
}

static void ble_detail_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    const node_ble_device_t *d = &s_link.ble_scan.devices[s_ble_sel];
    (void)snprintf(line, sizeof line, "%02x:%02x:%02x:%02x:%02x:%02x", d->addr[0], d->addr[1],
                   d->addr[2], d->addr[3], d->addr[4], d->addr[5]);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "type %u rssi %d len %u", (unsigned)d->addr_type,
                   (int)d->rssi, (unsigned)d->adv_len);
    draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    ble_adv_t adv;
    if (ble_adv_parse_ad(d->adv, (size_t)d->adv_len, &adv) != AKN_OK) {
        draw_line(s, y, "adv parse error", AKN_THEME_ERROR, AKN_THEME_BG);
    } else {
        if (adv.has_flags) {
            (void)snprintf(line, sizeof line, "flags 0x%02x", (unsigned)adv.flags);
        } else {
            (void)snprintf(line, sizeof line, "flags none");
        }
        draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
        y = (int16_t)(y + 12);
        char name[32];
        ble_dev_name(d, name, sizeof name);
        (void)snprintf(line, sizeof line, "name %s", name);
        draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
        y = (int16_t)(y + 12);
        if (adv.uuid16_len > 0u) {
            (void)snprintf(line, sizeof line, "uuid16 %u bytes", (unsigned)adv.uuid16_len);
            draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
            y = (int16_t)(y + 12);
        }
        if (adv.uuid128_len > 0u) {
            (void)snprintf(line, sizeof line, "uuid128 %u bytes", (unsigned)adv.uuid128_len);
            draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
            y = (int16_t)(y + 12);
        }
        if (adv.mfg_len > 0u) {
            (void)snprintf(line, sizeof line, "mfg %u bytes", (unsigned)adv.mfg_len);
            draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
            y = (int16_t)(y + 12);
        }
        if (adv.svc_data16_len > 0u) {
            (void)snprintf(line, sizeof line, "svc16 %u bytes", (unsigned)adv.svc_data16_len);
            draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
            y = (int16_t)(y + 12);
        }
        (void)snprintf(line, sizeof line, "beacon %s", ble_beacon_str(adv.beacon));
        draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK/BACK: list", AKN_THEME_FG,
              AKN_THEME_BG);
}

static void ble_setup_row_text(size_t row, char *out, size_t n)
{
    char ch[8];
    switch (row) {
        case ROW_L_MODE:
            (void)snprintf(out, n, "Mode: %s", k_ble_mode_labels[s_ble_mode_sel]);
            break;
        case ROW_L_CHANNEL:
            ble_chan_str(k_ble_channels[s_ble_ch_sel], ch, sizeof ch);
            (void)snprintf(out, n, "Channel: %s", ch);
            break;
        case ROW_L_INTERVAL:
            (void)snprintf(out, n, "Interval: %u ms",
                           (unsigned)k_ble_intervals_ms[s_ble_int_sel]);
            break;
        case ROW_L_DURATION:
            (void)snprintf(out, n, "Duration: %u s",
                           (unsigned)k_ble_durations_s[s_ble_dur_sel]);
            break;
        case ROW_L_START:
            (void)snprintf(out, n, "Start BLE adv");
            break;
        case ROW_L_COUNT:
            out[0] = '\0';
            break;
    }
}

static void ble_setup_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    (void)snprintf(line, sizeof line, "BLE adv node %u", (unsigned)s_node_id);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    for (size_t row = 0u; row < ROW_L_COUNT; row++) {
        ble_setup_row_text(row, line, sizeof line);
        bool sel = row == s_setup_row;
        draw_line(s, y, line, sel ? AKN_THEME_SEL_FG : AKN_THEME_FG,
                  sel ? AKN_THEME_SEL_BG : AKN_THEME_BG);
        y = (int16_t)(y + 14);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK select  BACK menu",
              AKN_THEME_FG, AKN_THEME_BG);
}

/* ---- passive PMKID capture setup / result (AKN-0032) ----------------------------------- */

static const char *pmkid_done_reason_str(uint8_t reason)
{
    switch (reason) {
        case (uint8_t)NODE_PMKID_DONE_COMPLETED:
            return "completed";
        case (uint8_t)NODE_PMKID_DONE_STOPPED:
            return "stopped";
        case (uint8_t)NODE_PMKID_DONE_ERROR:
            return "error";
        case (uint8_t)NODE_PMKID_DONE_ABORTED:
            return "aborted";
        default:
            return "unknown";
    }
}

static void pmkid_counts(uint8_t *pmkid_n, uint8_t *hs_n)
{
    *pmkid_n = 0u;
    *hs_n = 0u;
    for (uint8_t i = 0u; i < s_link.pmkid.count; i++) {
        if (s_link.pmkid.findings[i].kind == (uint8_t)NODE_PMKID_KIND_HS) {
            (*hs_n)++;
        } else {
            (*pmkid_n)++;
        }
    }
}

static void pmkid_row_text(size_t row, char *out, size_t n)
{
    switch (row) {
        case ROW_P_CHANNEL:
            (void)snprintf(out, n, "Channel: %u", (unsigned)s_pmkid_channel);
            break;
        case ROW_P_DURATION:
            (void)snprintf(out, n, "Duration: %u s",
                           (unsigned)k_pmkid_durations_s[s_pmkid_dur_sel]);
            break;
        case ROW_P_START:
            (void)snprintf(out, n, "Start capture");
            break;
        case ROW_P_COUNT:
            out[0] = '\0';
            break;
    }
}

static void pmkid_setup_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    (void)snprintf(line, sizeof line, "PMKID node %u", (unsigned)s_node_id);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    for (size_t row = 0u; row < ROW_P_COUNT; row++) {
        pmkid_row_text(row, line, sizeof line);
        bool sel = row == s_setup_row;
        draw_line(s, y, line, sel ? AKN_THEME_SEL_FG : AKN_THEME_FG,
                  sel ? AKN_THEME_SEL_BG : AKN_THEME_BG);
        y = (int16_t)(y + 14);
    }
    draw_line(s, (int16_t)(y + 2), "passive capture", AKN_THEME_ACTIVE, AKN_THEME_BG);
    draw_line(s, (int16_t)(y + 14), "no deauth from node", AKN_THEME_FG, AKN_THEME_BG);
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK select  BACK menu",
              AKN_THEME_FG, AKN_THEME_BG);
}

static const char *fail_text(node_link_done_t done, uint16_t node_err, akn_err_t last_err);

static void pmkid_result_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[64];
    uint8_t pmkid_n = 0u;
    uint8_t hs_n = 0u;
    pmkid_counts(&pmkid_n, &hs_n);
    bool ok = s_link.done == NODE_LINK_DONE_OK;
    (void)snprintf(line, sizeof line, "PMKID node %u", (unsigned)s_node_id);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    if (s_link.has_pmkid_done) {
        (void)snprintf(line, sizeof line, "found pmkid %u hs %u",
                       (unsigned)s_link.pmkid_done.pmkid_count,
                       (unsigned)s_link.pmkid_done.hs_count);
        draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
        y = (int16_t)(y + 12);
        (void)snprintf(line, sizeof line, "rx %lu eapol %lu",
                       (unsigned long)s_link.pmkid_done.rx_frames,
                       (unsigned long)s_link.pmkid_done.eapol_frames);
        draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
        y = (int16_t)(y + 12);
        (void)snprintf(line, sizeof line, "stop:%s tx%lu rx%lu",
                       pmkid_done_reason_str(s_link.pmkid_done.stop_reason),
                       (unsigned long)s_link.pmkid_done.tx_err,
                       (unsigned long)s_link.pmkid_done.rx_err);
        draw_line(s, y, line, ok ? AKN_THEME_ACTIVE : AKN_THEME_ERROR, AKN_THEME_BG);
    } else {
        (void)snprintf(line, sizeof line, "found pmkid %u hs %u", (unsigned)pmkid_n,
                       (unsigned)hs_n);
        draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
        y = (int16_t)(y + 12);
        draw_line(s, y, "rx - eapol -", AKN_THEME_FG, AKN_THEME_BG);
        y = (int16_t)(y + 12);
        (void)snprintf(line, sizeof line, "capture %s",
                       fail_text(s_link.done, s_link.node_error, s_link.last_err));
        draw_line(s, y, line, AKN_THEME_ERROR, AKN_THEME_BG);
    }
    y = (int16_t)(y + 14);
    if (s_link.pmkid.count == 0u) {
        draw_line(s, y, "No findings", AKN_THEME_FG, AKN_THEME_BG);
    }
    for (size_t j = 0u; j < PMKID_VISIBLE_FINDINGS; j++) {
        size_t idx = s_pmkid_top + j;
        if (idx >= s_link.pmkid.count) {
            break;
        }
        const node_link_pmkid_finding_t *fd = &s_link.pmkid.findings[idx];
        char ssid[40];
        sanitize_ssid(fd->ssid, fd->ssid_len, ssid, sizeof ssid);
        (void)snprintf(line, sizeof line, "%s %s",
                       fd->kind == (uint8_t)NODE_PMKID_KIND_HS ? "HS" : "PMKID", ssid);
        draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
        (void)snprintf(line, sizeof line, "%02x:%02x:%02x:%02x:%02x:%02x", fd->bssid[0],
                       fd->bssid[1], fd->bssid[2], fd->bssid[3], fd->bssid[4], fd->bssid[5]);
        draw_line(s, (int16_t)(y + 12), line, AKN_THEME_FG, AKN_THEME_BG);
        y = (int16_t)(y + 26);
    }
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK save  BACK menu  U/D scroll",
              AKN_THEME_FG, AKN_THEME_BG);
}

static void pmkid_saved_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[64];
    draw_line(s, y, "Saved .22000", AKN_THEME_ACTIVE, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    draw_line(s, y, s_pmkid_saved_path, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "findings %lu", (unsigned long)s_pmkid_saved_count);
    draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    draw_line(s, y, "cracking is a PC task", AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    draw_line(s, y, "hashcat -m 22000", AKN_THEME_FG, AKN_THEME_BG);
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK/BACK: menu", AKN_THEME_FG,
              AKN_THEME_BG);
}

static void ir_send_setup_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t y = (int16_t)(c.y + 4);
    char line[48];
    (void)snprintf(line, sizeof line, "IR send node %u", (unsigned)s_node_id);
    draw_line(s, y, line, AKN_THEME_ACCENT, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    const node_ir_capture_result_t *cap = &s_last_ir_capture;
    (void)snprintf(line, sizeof line, "proto %s", ir_proto_label(cap->protocol));
    draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "addr 0x%04X cmd 0x%02X", (unsigned)cap->address,
                   (unsigned)cap->command);
    draw_line(s, y, line, AKN_THEME_FG, AKN_THEME_BG);
    y = (int16_t)(y + 14);
    bool sel = s_setup_row == ROW_S_REPEATS;
    (void)snprintf(line, sizeof line, "Repeats: %u", (unsigned)(s_ir_repeat_sel + 1u));
    draw_line(s, y, line, sel ? AKN_THEME_SEL_FG : AKN_THEME_FG,
              sel ? AKN_THEME_SEL_BG : AKN_THEME_BG);
    y = (int16_t)(y + 14);
    sel = s_setup_row == ROW_S_START;
    draw_line(s, y, "Send code", sel ? AKN_THEME_SEL_FG : AKN_THEME_FG,
              sel ? AKN_THEME_SEL_BG : AKN_THEME_BG);
    draw_line(s, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK run  BACK menu",
              AKN_THEME_FG, AKN_THEME_BG);
}

/* ---- app render -------------------------------------------------------------------------- */

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    switch (s_mode) {
        case MODE_WARN:
            warn_render(s);
            break;
        case MODE_HOME:
            home_render(s);
            break;
        case MODE_DISCOVERING:
            discovering_render(s);
            break;
        case MODE_CMD:
            cmd_render(s);
            break;
        case MODE_RUNNING:
            running_render(s);
            break;
        case MODE_RESULT:
            result_render(s);
            break;
        case MODE_SCAN:
            scan_render(s);
            break;
        case MODE_DEAUTH_SETUP:
            deauth_setup_render(s);
            break;
        case MODE_BEACON_SETUP:
            beacon_setup_render(s);
            break;
        case MODE_BLE_SCAN:
            ble_scan_render(s);
            break;
        case MODE_BLE_DETAIL:
            ble_detail_render(s);
            break;
        case MODE_BLE_SETUP:
            ble_setup_render(s);
            break;
        case MODE_PMKID_SETUP:
            pmkid_setup_render(s);
            break;
        case MODE_PMKID_RESULT:
            pmkid_result_render(s);
            break;
        case MODE_PMKID_SAVED:
            pmkid_saved_render(s);
            break;
        case MODE_IR_SEND_SETUP:
            ir_send_setup_render(s);
            break;
        case MODE_EDIT:
            editor_render(s);
            break;
    }
}

/* ---- operation result -------------------------------------------------------------------- */

static const char *fail_text(node_link_done_t done, uint16_t node_err, akn_err_t last_err)
{
    if (done == NODE_LINK_DONE_TIMEOUT) {
        return "timeout";
    }
    if (done == NODE_LINK_DONE_ABORTED) {
        return "aborted";
    }
    if (node_err != (uint16_t)NODE_ERR_NONE) {
        return node_link_error_str(node_err);
    }
    return akn_err_str(last_err);
}

static const char *op_name(op_kind_t op)
{
    switch (op) {
        case OP_DISCOVER:
            return "discover";
        case OP_PING:
            return "ping";
        case OP_STATUS:
            return "status";
        case OP_SCAN:
            return "scan";
        case OP_DEAUTH:
            return "deauth";
        case OP_BEACON:
            return "beacon";
        case OP_BLE_SCAN:
            return "ble scan";
        case OP_BLE_ADV:
            return "ble adv";
        case OP_PMKID:
            return "pmkid";
        case OP_NFC:
            return "nfc";
        case OP_IR_CAPTURE:
            return "ir capture";
        case OP_IR_SEND:
            return "ir send";
        case OP_NONE:
            break;
    }
    return "none";
}

static void dispatch_done(uint64_t now_us)
{
    (void)now_us;
    op_kind_t op = s_op;
    s_op = OP_NONE;
    node_link_done_t done = s_link.done;
    node_link_stop_reason_t reason = s_link.stop_reason;
    bool ok = done == NODE_LINK_DONE_OK;
    switch (op) {
        case OP_DISCOVER:
            s_mode = MODE_HOME;
            s_home_sel = 0u;
            AKN_LOGI("node", "discover done count=%u result=%s", (unsigned)node_total(),
                     node_link_done_str(done));
            break;
        case OP_PING:
            res_begin(ok ? AKN_THEME_ACTIVE : AKN_THEME_ERROR);
            if (ok) {
                res_add("PONG node %u", (unsigned)s_node_id);
                res_add("uptime %lu s", (unsigned long)(s_link.last_pong.uptime_ms / 1000u));
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ping done uptime=%lu",
                         (unsigned long)(s_link.last_pong.uptime_ms / 1000u));
            } else {
                res_add("Ping %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ping done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_RESULT;
            break;
        case OP_STATUS:
            res_begin(ok ? AKN_THEME_ACTIVE : AKN_THEME_ERROR);
            if (ok && s_link.has_status) {
                const node_status_t *st = &s_link.last_status;
                res_add("STATUS node %u", (unsigned)s_node_id);
                res_add("uptime %lu s", (unsigned long)(st->uptime_ms / 1000u));
                res_add("channel %u", (unsigned)st->channel);
                res_add("tx ok %lu err %lu", (unsigned long)st->tx_ok,
                        (unsigned long)st->tx_err);
                res_add("last error %s", node_link_error_str(st->last_error));
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "status done ch=%u tx_ok=%lu tx_err=%lu last_err=%u",
                         (unsigned)st->channel, (unsigned long)st->tx_ok,
                         (unsigned long)st->tx_err, (unsigned)st->last_error);
            } else {
                res_add("Status %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "status done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_RESULT;
            break;
        case OP_SCAN:
            if (ok) {
                s_scan_sel = 0u;
                s_scan_top = 0u;
                s_mode = MODE_SCAN;
                AKN_LOGI("node", "scan done chunks=%u aps=%u",
                         (unsigned)s_link.scan.chunks_total, (unsigned)s_link.scan.count);
            } else {
                res_begin(AKN_THEME_ERROR);
                res_add("Scan %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("OK/BACK: menu");
                s_mode = MODE_RESULT;
                AKN_LOGI("node", "scan done result=%s", node_link_done_str(done));
            }
            break;
        case OP_DEAUTH:
            res_begin(AKN_THEME_ACTIVE);
            if (ok && s_link.has_deauth_done) {
                const node_deauth_done_t *d = &s_link.deauth_done;
                res_add("DEAUTH_DONE node %u", (unsigned)s_node_id);
                res_add("sent %lu ok %lu err %lu", (unsigned long)d->sent,
                        (unsigned long)d->tx_ok, (unsigned long)d->tx_err);
                res_add("reason %s", deauth_reason_str(d->reason));
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "deauth done sent=%lu tx_ok=%lu tx_err=%lu reason=%s",
                         (unsigned long)d->sent, (unsigned long)d->tx_ok,
                         (unsigned long)d->tx_err, deauth_reason_str(d->reason));
            } else if (done == NODE_LINK_DONE_ABORTED) {
                s_res_color = AKN_THEME_ERROR;
                res_add("Deauth aborted");
                res_add("node may still run");
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "deauth done result=aborted");
            } else {
                s_res_color = AKN_THEME_ERROR;
                res_add("Deauth %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("node may still run");
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "deauth done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_RESULT;
            break;
        case OP_BEACON:
            res_begin(ok ? AKN_THEME_ACTIVE : AKN_THEME_ERROR);
            if (ok && reason == NODE_LINK_STOP_AUTO_STOP) {
                res_add("Beacon auto-stop at 60 s");
                res_add("node %u", (unsigned)s_node_id);
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "beacon done reason=auto-stop auto=1");
            } else if (ok) {
                res_add("Beacon stopped: %s", node_link_stop_reason_str(reason));
                res_add("node %u", (unsigned)s_node_id);
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "beacon done reason=%s auto=%u",
                         node_link_stop_reason_str(reason),
                         s_link.beacon_auto_stopped ? 1u : 0u);
            } else if (done == NODE_LINK_DONE_ABORTED) {
                s_res_color = AKN_THEME_ERROR;
                res_add("Beacon aborted");
                res_add("node may still run");
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "beacon done result=aborted");
            } else {
                s_res_color = AKN_THEME_ERROR;
                res_add("Beacon %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("node may run to 60 s");
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "beacon done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_RESULT;
            break;
        case OP_BLE_SCAN:
            if (ok) {
                s_ble_sel = 0u;
                s_ble_top = 0u;
                s_mode = MODE_BLE_SCAN;
                AKN_LOGI("node", "ble scan done chunks=%u devs=%u",
                         (unsigned)s_link.ble_scan.chunks_total,
                         (unsigned)s_link.ble_scan.count);
            } else {
                res_begin(AKN_THEME_ERROR);
                res_add("BLE scan %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("OK/BACK: menu");
                s_mode = MODE_RESULT;
                AKN_LOGI("node", "ble scan done result=%s", node_link_done_str(done));
            }
            break;
        case OP_PMKID:
            if (s_pmkid_tuned) {
                akn_err_t cerr = akn_node_link_set_channel(LINK_CHANNEL_DEFAULT);
                s_pmkid_tuned = false;
                if (cerr == AKN_OK) {
                    AKN_LOGI("node", "pmkid radio restored ch=%u",
                             (unsigned)LINK_CHANNEL_DEFAULT);
                } else {
                    AKN_LOGW("node", "pmkid radio restore failed: %s", akn_err_str(cerr));
                }
            }
            s_pmkid_top = 0u;
            if (s_link.has_pmkid_done) {
                const node_pmkid_done_t *pd = &s_link.pmkid_done;
                AKN_LOGI("node",
                         "pmkid done reason=%s pmkid=%u hs=%u rx=%lu eapol=%lu txerr=%lu "
                         "rxerr=%lu",
                         pmkid_done_reason_str(pd->stop_reason), (unsigned)pd->pmkid_count,
                         (unsigned)pd->hs_count, (unsigned long)pd->rx_frames,
                         (unsigned long)pd->eapol_frames, (unsigned long)pd->tx_err,
                         (unsigned long)pd->rx_err);
            } else {
                AKN_LOGI("node", "pmkid done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_PMKID_RESULT;
            break;
        case OP_BLE_ADV:
            res_begin(ok ? AKN_THEME_ACTIVE : AKN_THEME_ERROR);
            if (ok && reason == NODE_LINK_STOP_AUTO_STOP) {
                res_add("BLE adv auto-stop at 60 s");
                res_add("node %u", (unsigned)s_node_id);
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ble adv done reason=auto-stop auto=1");
            } else if (ok) {
                res_add("BLE adv stopped: %s", node_link_stop_reason_str(reason));
                res_add("node %u", (unsigned)s_node_id);
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ble adv done reason=%s auto=%u",
                         node_link_stop_reason_str(reason),
                         s_link.ble_adv_auto_stopped ? 1u : 0u);
            } else if (done == NODE_LINK_DONE_ABORTED) {
                s_res_color = AKN_THEME_ERROR;
                res_add("BLE adv aborted");
                res_add("node may run to 60 s");
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ble adv done result=aborted");
            } else {
                s_res_color = AKN_THEME_ERROR;
                res_add("BLE adv %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("node may run to 60 s");
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ble adv done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_RESULT;
            break;
        case OP_NFC:
            res_begin(ok ? AKN_THEME_ACTIVE : AKN_THEME_ERROR);
            if (ok && s_link.has_nfc_tag) {
                const node_nfc_tag_t *tag = &s_link.nfc_tag;
                res_add("NFC node %u", (unsigned)s_node_id);
                if (tag->found) {
                    char uid[48];
                    nfc_uid_text(tag, uid, sizeof uid);
                    res_add("UID %s", uid);
                    res_add("ATQA 0x%04X SAK 0x%02X", (unsigned)tag->atqa, (unsigned)tag->sak);
                    res_add("type %s", node_nfc_type_str(tag->type));
                    AKN_LOGI("node", "nfc done found=1 type=%u",
                             (unsigned)tag->type);
                } else {
                    res_add("no tag");
                    AKN_LOGI("node", "nfc done found=0 no_tag=1");
                }
                res_add("OK/BACK: menu");
            } else {
                res_add("NFC %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "nfc done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_RESULT;
            invalidate_all();
            break;
        case OP_IR_CAPTURE:
            res_begin(ok ? AKN_THEME_ACTIVE : AKN_THEME_ERROR);
            if (ok && s_link.has_ir_capture) {
                const node_ir_capture_result_t *cap = &s_link.ir_capture;
                s_last_ir_capture = *cap;
                s_has_ir_capture = true;
                res_add("IR capture node %u", (unsigned)s_node_id);
                if (cap->protocol == NODE_PROTO_IR_PROTO_RAW) {
                    if (cap->raw_count == 0u) {
                        res_add("no signal");
                    } else {
                        res_add("RAW raw=%u", (unsigned)cap->raw_count);
                    }
                } else {
                    res_add("%s addr=0x%04X cmd=0x%02X", ir_proto_label(cap->protocol),
                            (unsigned)cap->address, (unsigned)cap->command);
                    res_add("bits %u/%u r=%u t=%u", (unsigned)cap->addr_bits,
                            (unsigned)cap->cmd_bits,
                            (cap->flags & NODE_PROTO_IR_FLAG_REPEAT) != 0u ? 1u : 0u,
                            (cap->flags & NODE_PROTO_IR_FLAG_TOGGLE) != 0u ? 1u : 0u);
                    res_add("raw %u", (unsigned)cap->raw_count);
                }
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ir capture done proto=%s raw=%u",
                         ir_proto_label(cap->protocol), (unsigned)cap->raw_count);
            } else {
                res_add("IR capture %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ir capture done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_RESULT;
            invalidate_all();
            break;
        case OP_IR_SEND:
            res_begin(ok ? AKN_THEME_ACTIVE : AKN_THEME_ERROR);
            if (ok) {
                res_add("IR sent node %u", (unsigned)s_node_id);
                res_add("proto %s repeats %u", ir_proto_label(s_last_ir_send_cfg.protocol),
                        (unsigned)s_last_ir_send_cfg.repeats);
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ir send done proto=%s repeats=%u result=ok",
                         ir_proto_label(s_last_ir_send_cfg.protocol),
                         (unsigned)s_last_ir_send_cfg.repeats);
            } else {
                res_add("IR send %s", fail_text(done, s_link.node_error, s_link.last_err));
                res_add("OK/BACK: menu");
                AKN_LOGI("node", "ir send done result=%s", node_link_done_str(done));
            }
            s_mode = MODE_RESULT;
            invalidate_all();
            break;
        case OP_NONE:
            break;
    }
    invalidate_all();
}

static void app_step(void)
{
    uint64_t now = akn_hal_now_us();
    bool activity = false;
    if (s_port_open) {
        akn_node_link_rx_t f;
        for (unsigned i = 0u; i < AKN_NODE_LINK_RX_QUEUE_LEN; i++) {
            if (!akn_node_link_rx_poll(&f)) {
                break;
            }
            node_link_on_frame(&s_link, f.data, f.len, now, f.has_src ? f.src_mac : NULL,
                               f.rssi, f.has_rssi);
            if (s_op == OP_PMKID && !s_pmkid_tuned &&
                s_link.state == NODE_LINK_STATE_PMKID_RUNNING) {
                akn_err_t terr = akn_node_link_set_channel(s_last_pmkid_cfg.channel);
                s_pmkid_tuned = true;
                if (terr == AKN_OK) {
                    AKN_LOGI("node", "pmkid tuned ch=%u",
                             (unsigned)s_last_pmkid_cfg.channel);
                } else {
                    AKN_LOGW("node", "pmkid tune failed: %s", akn_err_str(terr));
                }
            }
            activity = true;
        }
    }
    if (node_link_busy(&s_link)) {
        node_link_tick(&s_link, now);
        activity = true;
    }
    if (s_op != OP_NONE && !node_link_busy(&s_link) &&
        s_link.done != NODE_LINK_DONE_NONE) {
        dispatch_done(now);
        activity = true;
    }
    if (activity) {
        invalidate_all();
    }
}

/* ---- operation launch -------------------------------------------------------------------- */

static void start_discover(void)
{
    akn_err_t err = node_link_discover(&s_link, akn_hal_now_us(),
                                       NODE_LINK_DISCOVER_WINDOW_MS);
    if (err != AKN_OK) {
        AKN_LOGW("node", "discover refused: %s", akn_err_str(err));
        akn_buzzer_reject();
        return;
    }
    s_op = OP_DISCOVER;
    s_mode = MODE_DISCOVERING;
    s_home_sel = 0u;
    AKN_LOGI("node", "discover start window=%u", (unsigned)NODE_LINK_DISCOVER_WINDOW_MS);
    invalidate_all();
    akn_buzzer_click();
}

static void start_ping(void)
{
    akn_err_t err = node_link_ping(&s_link, akn_hal_now_us(), s_node_id);
    if (err != AKN_OK) {
        AKN_LOGW("node", "ping refused: %s", akn_err_str(err));
        akn_buzzer_reject();
        return;
    }
    s_op = OP_PING;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "ping start node=%u", (unsigned)s_node_id);
    invalidate_all();
    akn_buzzer_click();
}

static void start_status(void)
{
    akn_err_t err = node_link_status(&s_link, akn_hal_now_us(), s_node_id);
    if (err != AKN_OK) {
        AKN_LOGW("node", "status refused: %s", akn_err_str(err));
        akn_buzzer_reject();
        return;
    }
    s_op = OP_STATUS;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "status start node=%u", (unsigned)s_node_id);
    invalidate_all();
    akn_buzzer_click();
}

static void start_scan(void)
{
    akn_err_t err = node_link_scan(&s_link, akn_hal_now_us(), s_node_id);
    if (err != AKN_OK) {
        AKN_LOGW("node", "scan refused: %s", akn_err_str(err));
        akn_buzzer_reject();
        return;
    }
    s_op = OP_SCAN;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "scan start node=%u", (unsigned)s_node_id);
    invalidate_all();
    akn_buzzer_click();
}

static void start_ble_scan(void)
{
    akn_err_t err = node_link_ble_scan(&s_link, akn_hal_now_us(), s_node_id,
                                       NODE_LINK_BLE_SCAN_DEFAULT_DURATION_S);
    if (err != AKN_OK) {
        AKN_LOGW("node", "ble scan refused: %s", akn_err_str(err));
        akn_buzzer_reject();
        return;
    }
    s_op = OP_BLE_SCAN;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "ble scan start node=%u dur=%u", (unsigned)s_node_id,
             (unsigned)NODE_LINK_BLE_SCAN_DEFAULT_DURATION_S);
    invalidate_all();
    akn_buzzer_click();
}

static bool build_deauth_cfg(node_link_deauth_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    if (!parse_hex_mac(s_bssid, cfg->bssid)) {
        return false;
    }
    cfg->broadcast = s_deauth_broadcast;
    if (!cfg->broadcast && !parse_hex_mac(s_client, cfg->client)) {
        return false;
    }
    cfg->channel = s_deauth_channel;
    cfg->reason = (uint8_t)NODE_LINK_DEAUTH_REASON_DEFAULT;
    cfg->duration_ms = k_deauth_durations_ms[s_deauth_dur_sel];
    cfg->interval_ms = (uint16_t)NODE_LINK_DEAUTH_INTERVAL_DEFAULT_MS;
    return node_link_validate_deauth(cfg) == AKN_OK;
}

static void deauth_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("node", "deauth cancelled");
        return;
    }
    akn_err_t err = node_link_deauth(&s_link, akn_hal_now_us(), s_node_id, &s_pending_deauth);
    if (err != AKN_OK) {
        AKN_LOGW("node", "deauth start failed: %s", akn_err_str(err));
        alert_error("Deauth error", "start failed", err);
        return;
    }
    s_last_deauth_cfg = s_pending_deauth;
    s_op = OP_DEAUTH;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "deauth start node=%u ch=%u dur=%u broadcast=%u", (unsigned)s_node_id,
             (unsigned)s_last_deauth_cfg.channel, (unsigned)s_last_deauth_cfg.duration_ms,
             s_last_deauth_cfg.broadcast ? 1u : 0u);
    invalidate_all();
    akn_buzzer_click();
}

static void ask_deauth(void)
{
    node_link_deauth_cfg_t cfg;
    if (!build_deauth_cfg(&cfg)) {
        AKN_LOGW("node", "deauth refused: invalid setup");
        alert("Invalid setup", "Check BSSID, client and channel.");
        return;
    }
    s_pending_deauth = cfg;
    char msg[160];
    (void)snprintf(msg, sizeof msg, "ch=%u %s dur=%u ms\nBSSID %s\nclient %s\nauthorised lab only",
                   (unsigned)cfg.channel, cfg.broadcast ? "broadcast" : "client",
                   (unsigned)cfg.duration_ms, s_bssid,
                   cfg.broadcast ? "broadcast" : s_client);
    AKN_LOGI("node", "deauth confirm ch=%u dur=%u broadcast=%u", (unsigned)cfg.channel,
             (unsigned)cfg.duration_ms, cfg.broadcast ? 1u : 0u);
    (void)akn_ui_dialog_confirm("Start deauth?", msg, deauth_confirmed, NULL);
}

static bool build_beacon_cfg(node_link_beacon_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    if (s_ssid_len < 1u || s_ssid_len > NODE_PROTO_SSID_MAX) {
        return false;
    }
    cfg->channel = s_beacon_channel;
    cfg->ssid_len = s_ssid_len;
    memcpy(cfg->ssid, s_ssid, (size_t)s_ssid_len);
    cfg->interval_ms = k_beacon_intervals_ms[s_beacon_int_sel];
    cfg->duration_ms = (uint32_t)k_beacon_durations_s[s_beacon_dur_sel] * 1000u;
    return node_link_validate_beacon(cfg) == AKN_OK;
}

static void beacon_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("node", "beacon cancelled");
        return;
    }
    akn_err_t err = node_link_beacon_start(&s_link, akn_hal_now_us(), s_node_id,
                                           &s_pending_beacon);
    if (err != AKN_OK) {
        AKN_LOGW("node", "beacon start failed: %s", akn_err_str(err));
        alert_error("Beacon error", "start failed", err);
        return;
    }
    s_last_beacon_cfg = s_pending_beacon;
    s_op = OP_BEACON;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "beacon start node=%u ch=%u int=%u dur=%u", (unsigned)s_node_id,
             (unsigned)s_last_beacon_cfg.channel, (unsigned)s_last_beacon_cfg.interval_ms,
             (unsigned)s_last_beacon_cfg.duration_ms);
    invalidate_all();
    akn_buzzer_click();
}

static void ask_beacon(void)
{
    node_link_beacon_cfg_t cfg;
    if (!build_beacon_cfg(&cfg)) {
        AKN_LOGW("node", "beacon refused: invalid setup");
        alert("Invalid setup", "SSID 1-32 and valid parameters.");
        return;
    }
    s_pending_beacon = cfg;
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "ch=%u int=%u ms dur=%u s\nSSID %s\nnode will auto-stop at 60 s\n"
                   "exit: node keeps running",
                   (unsigned)cfg.channel, (unsigned)cfg.interval_ms,
                   (unsigned)(cfg.duration_ms / 1000u), s_ssid);
    AKN_LOGI("node", "beacon confirm ch=%u int=%u dur=%u ssid_len=%u", (unsigned)cfg.channel,
             (unsigned)cfg.interval_ms, (unsigned)cfg.duration_ms, (unsigned)cfg.ssid_len);
    (void)akn_ui_dialog_confirm("Start beacon spam?", msg, beacon_confirmed, NULL);
}

static bool build_ble_adv_cfg(node_link_ble_adv_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->channel = k_ble_channels[s_ble_ch_sel];
    cfg->mode = k_ble_adv_modes[s_ble_mode_sel];
    cfg->interval_ms = k_ble_intervals_ms[s_ble_int_sel];
    cfg->duration_s = k_ble_durations_s[s_ble_dur_sel];
    return node_link_validate_ble_adv(cfg) == AKN_OK;
}

static void ble_adv_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("node", "ble adv cancelled");
        return;
    }
    akn_err_t err = node_link_ble_adv_start(&s_link, akn_hal_now_us(), s_node_id,
                                            &s_pending_ble_adv);
    if (err != AKN_OK) {
        AKN_LOGW("node", "ble adv start failed: %s", akn_err_str(err));
        alert_error("BLE adv error", "start failed", err);
        return;
    }
    s_last_ble_adv_cfg = s_pending_ble_adv;
    s_op = OP_BLE_ADV;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "ble adv start node=%u mode=%u ch=%u int=%u dur=%u", (unsigned)s_node_id,
             (unsigned)s_last_ble_adv_cfg.mode, (unsigned)s_last_ble_adv_cfg.channel,
             (unsigned)s_last_ble_adv_cfg.interval_ms,
             (unsigned)s_last_ble_adv_cfg.duration_s);
    invalidate_all();
    akn_buzzer_click();
}

static void ask_ble_adv(void)
{
    node_link_ble_adv_cfg_t cfg;
    if (!build_ble_adv_cfg(&cfg)) {
        AKN_LOGW("node", "ble adv refused: invalid setup");
        alert("Invalid setup", "Check BLE adv parameters.");
        return;
    }
    s_pending_ble_adv = cfg;
    char ch[8];
    ble_chan_str(cfg.channel, ch, sizeof ch);
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "mode %s ch=%s int=%u ms dur=%u s\nauthorised lab only\n"
                   "node will auto-stop at 60 s\nexit: node keeps running",
                   ble_mode_label(cfg.mode), ch, (unsigned)cfg.interval_ms,
                   (unsigned)cfg.duration_s);
    AKN_LOGI("node", "ble adv confirm mode=%u ch=%u int=%u dur=%u", (unsigned)cfg.mode,
             (unsigned)cfg.channel, (unsigned)cfg.interval_ms, (unsigned)cfg.duration_s);
    (void)akn_ui_dialog_confirm("Start BLE adv spam?", msg, ble_adv_confirmed, NULL);
}

static uint8_t pmkid_channel_default(void)
{
    uint8_t ch = PMKID_CHANNEL_DEFAULT;
    int best = -128;
    for (size_t i = 0u; i < s_link.scan.count; i++) {
        const node_scan_ap_t *ap = &s_link.scan.aps[i];
        if ((int)ap->rssi > best && ap->channel >= 1u && ap->channel <= 14u) {
            best = (int)ap->rssi;
            ch = ap->channel;
        }
    }
    return ch;
}

static void start_pmkid_capture(void)
{
    akn_err_t err = node_link_pmkid_start(&s_link, akn_hal_now_us(), s_node_id,
                                          &s_pending_pmkid);
    if (err != AKN_OK) {
        AKN_LOGW("node", "pmkid start failed: %s", akn_err_str(err));
        alert_error("PMKID error", "start failed", err);
        return;
    }
    s_last_pmkid_cfg = s_pending_pmkid;
    s_op = OP_PMKID;
    s_mode = MODE_RUNNING;
    s_pmkid_tuned = false;
    AKN_LOGI("node", "pmkid start node=%u ch=%u dur=%u", (unsigned)s_node_id,
             (unsigned)s_last_pmkid_cfg.channel, (unsigned)s_last_pmkid_cfg.duration_s);
    invalidate_all();
    akn_buzzer_click();
}

static void pmkid_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("node", "pmkid cancelled");
        return;
    }
    start_pmkid_capture();
}

static void ask_pmkid(void)
{
    node_link_pmkid_cfg_t cfg = {.channel = s_pmkid_channel,
                                 .duration_s = k_pmkid_durations_s[s_pmkid_dur_sel]};
    if (node_link_validate_pmkid(&cfg) != AKN_OK) {
        AKN_LOGW("node", "pmkid refused: invalid setup");
        alert("Invalid setup", "Check channel 1-14 and duration 5-60 s.");
        return;
    }
    s_pending_pmkid = cfg;
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "ch=%u dur=%u s\nauthorised lab only\n"
                   "passive capture - no deauth from node\nexit: node keeps running",
                   (unsigned)cfg.channel, (unsigned)cfg.duration_s);
    AKN_LOGI("node", "pmkid confirm ch=%u dur=%u", (unsigned)cfg.channel,
             (unsigned)cfg.duration_s);
    (void)akn_ui_dialog_confirm("Start PMKID capture?", msg, pmkid_confirmed, NULL);
}

static bool adjust_pmkid_row(int dir)
{
    switch (s_setup_row) {
        case ROW_P_CHANNEL:
            if (dir > 0) {
                s_pmkid_channel = (uint8_t)(s_pmkid_channel % 14u + 1u);
            } else {
                s_pmkid_channel = (uint8_t)((s_pmkid_channel + 12u) % 14u + 1u);
            }
            AKN_LOGI("node", "pmkid channel %u", (unsigned)s_pmkid_channel);
            return true;
        case ROW_P_DURATION: {
            size_t n = sizeof k_pmkid_durations_s / sizeof k_pmkid_durations_s[0];
            s_pmkid_dur_sel =
                dir > 0 ? (s_pmkid_dur_sel + 1u) % n : (s_pmkid_dur_sel + n - 1u) % n;
            AKN_LOGI("node", "pmkid duration %u",
                     (unsigned)k_pmkid_durations_s[s_pmkid_dur_sel]);
            return true;
        }
        default:
            return false;
    }
}

static void activate_pmkid_row(void)
{
    switch (s_setup_row) {
        case ROW_P_CHANNEL:
        case ROW_P_DURATION:
            if (adjust_pmkid_row(1)) {
                invalidate_all();
                akn_buzzer_click();
            }
            return;
        case ROW_P_START:
            ask_pmkid();
            return;
        case ROW_P_COUNT:
            return;
    }
}

static void pmkid_save_action(void)
{
    if (s_link.pmkid.count == 0u) {
        AKN_LOGI("node", "pmkid save refused: no findings");
        alert("Nothing to save", "No PMKID or handshake was captured.");
        return;
    }
    char path[NODE_PMKID_SAVE_PATH_MAX];
    uint32_t saved = 0u;
    akn_err_t err = node_pmkid_save_findings(&s_link.pmkid, path, sizeof path, &saved);
    if (err != AKN_OK) {
        AKN_LOGW("node", "pmkid save failed: %s", akn_err_str(err));
        alert_error("Save error", "save failed", err);
        return;
    }
    (void)snprintf(s_pmkid_saved_path, sizeof s_pmkid_saved_path, "%s", path);
    s_pmkid_saved_count = saved;
    AKN_LOGI("node", "pmkid saved findings=%lu", (unsigned long)saved);
    s_mode = MODE_PMKID_SAVED;
    invalidate_all();
    akn_buzzer_click();
}

/* ---- optional NFC / IR commands (AKN-0036) ---------------------------------------------- */

static void start_nfc_read(void)
{
    akn_err_t err =
        node_link_nfc_read(&s_link, akn_hal_now_us(), s_node_id, NFC_TIMEOUT_S_DEFAULT);
    if (err != AKN_OK) {
        AKN_LOGW("node", "nfc refused: %s", akn_err_str(err));
        akn_buzzer_reject();
        return;
    }
    s_op = OP_NFC;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "nfc start node=%u timeout=%u", (unsigned)s_node_id,
             (unsigned)NFC_TIMEOUT_S_DEFAULT);
    invalidate_all();
    akn_buzzer_click();
}

static void start_ir_capture(void)
{
    akn_err_t err = node_link_ir_capture(&s_link, akn_hal_now_us(), s_node_id,
                                          IR_CAPTURE_DURATION_S_DEFAULT);
    if (err != AKN_OK) {
        AKN_LOGW("node", "ir capture refused: %s", akn_err_str(err));
        akn_buzzer_reject();
        return;
    }
    s_op = OP_IR_CAPTURE;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "ir capture start node=%u dur=%u", (unsigned)s_node_id,
             (unsigned)IR_CAPTURE_DURATION_S_DEFAULT);
    invalidate_all();
    akn_buzzer_click();
}

static bool build_ir_send_cfg(node_link_ir_send_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->protocol = s_last_ir_capture.protocol;
    cfg->flags = (s_last_ir_capture.flags & NODE_PROTO_IR_FLAG_TOGGLE) != 0u
                     ? (uint8_t)NODE_PROTO_IR_SEND_FLAG_TOGGLE
                     : 0u;
    cfg->address = s_last_ir_capture.address;
    cfg->command = s_last_ir_capture.command;
    cfg->repeats = (uint8_t)(s_ir_repeat_sel + 1u);
    return node_link_validate_ir_send(cfg) == AKN_OK;
}

static void ir_send_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("node", "ir send cancelled");
        return;
    }
    akn_err_t err = node_link_ir_send(&s_link, akn_hal_now_us(), s_node_id, &s_pending_ir_send);
    if (err != AKN_OK) {
        AKN_LOGW("node", "ir send start failed: %s", akn_err_str(err));
        alert_error("IR send error", "start failed", err);
        return;
    }
    s_last_ir_send_cfg = s_pending_ir_send;
    s_op = OP_IR_SEND;
    s_mode = MODE_RUNNING;
    AKN_LOGI("node", "ir send start node=%u proto=%s repeats=%u", (unsigned)s_node_id,
             ir_proto_label(s_last_ir_send_cfg.protocol),
             (unsigned)s_last_ir_send_cfg.repeats);
    invalidate_all();
    akn_buzzer_click();
}

static void ask_ir_send(void)
{
    node_link_ir_send_cfg_t cfg;
    if (!build_ir_send_cfg(&cfg)) {
        AKN_LOGW("node", "ir send refused: invalid setup");
        alert("Invalid setup", "IR code is not sendable.");
        return;
    }
    s_pending_ir_send = cfg;
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "proto %s addr=0x%04X cmd=0x%02X\nrepeats=%u\n"
                   "authorised lab only\nown devices only",
                   ir_proto_label(cfg.protocol), (unsigned)cfg.address, (unsigned)cfg.command,
                   (unsigned)cfg.repeats);
    AKN_LOGI("node", "ir send confirm proto=%s repeats=%u", ir_proto_label(cfg.protocol),
             (unsigned)cfg.repeats);
    (void)akn_ui_dialog_confirm("Send IR code?", msg, ir_send_confirmed, NULL);
}

static void open_ir_send_setup(void)
{
    if (!s_has_ir_capture) {
        AKN_LOGI("node", "ir send refused: no capture");
        alert("No IR code", "Run IR capture first.");
        return;
    }
    if (s_last_ir_capture.protocol == NODE_PROTO_IR_PROTO_RAW ||
        s_last_ir_capture.raw_count == 0u) {
        AKN_LOGI("node", "ir send refused: raw capture");
        alert("No IR code", "Capture a decodable IR code first.");
        return;
    }
    s_ir_repeat_sel = IR_REPEATS_DEFAULT - 1u;
    s_setup_row = 0u;
    s_mode = MODE_IR_SEND_SETUP;
    AKN_LOGI("node", "ir send setup proto=%s repeats=%u",
             ir_proto_label(s_last_ir_capture.protocol), (unsigned)IR_REPEATS_DEFAULT);
    invalidate_all();
    akn_buzzer_click();
}

static void activate_ir_send_row(void)
{
    switch (s_setup_row) {
        case ROW_S_REPEATS: {
            size_t n = NODE_PROTO_IR_MAX_REPEATS;
            s_ir_repeat_sel = (s_ir_repeat_sel + 1u) % n;
            AKN_LOGI("node", "ir send repeats %u", (unsigned)(s_ir_repeat_sel + 1u));
            invalidate_all();
            akn_buzzer_click();
            return;
        }
        case ROW_S_START:
            ask_ir_send();
            return;
        case ROW_S_COUNT:
            return;
    }
}

/* ---- input handling ---------------------------------------------------------------------- */

static void open_link(void)
{
    akn_err_t err = akn_node_link_open(LINK_CHANNEL_DEFAULT);
    if (err != AKN_OK) {
        AKN_LOGW("node", "open failed: %s", akn_err_str(err));
        alert_error("Radio error", "open failed", err);
        return;
    }
    s_port_open = true;
    s_mode = MODE_HOME;
    s_home_sel = 0u;
    AKN_LOGI("node", "open ch=%u single radio: node link owns Wi-Fi",
             (unsigned)LINK_CHANNEL_DEFAULT);
    invalidate_all();
    akn_buzzer_click();
}

static bool edit_event(const akn_event_t *e)
{
    const bool press_or_repeat =
        e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    const akn_key_t key = (akn_key_t)e->key.key;
    if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
        if (!editor_adjust(key == AKN_KEY_DOWN ? 1 : -1)) {
            akn_buzzer_reject();
        }
        invalidate_all();
        return true;
    }
    if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && press_or_repeat) {
        if (key == AKN_KEY_LEFT && s_edit_cursor > 0u) {
            s_edit_cursor--;
        } else if (key == AKN_KEY_RIGHT && s_edit_cursor < s_edit_len) {
            s_edit_cursor++;
        }
        invalidate_all();
        return true;
    }
    if (key == AKN_KEY_OK && e->key.action == AKN_KEY_SHORT) {
        if (!editor_ok()) {
            akn_buzzer_reject();
        }
        invalidate_all();
        return true;
    }
    if (key == AKN_KEY_BACK && e->key.action == AKN_KEY_SHORT) {
        editor_finish();
        return true;
    }
    return true;
}

static bool adjust_deauth_row(int dir)
{
    switch (s_setup_row) {
        case ROW_D_TARGET:
            s_deauth_broadcast = !s_deauth_broadcast;
            AKN_LOGI("node", "deauth target broadcast=%u", s_deauth_broadcast ? 1u : 0u);
            return true;
        case ROW_D_CHANNEL:
            if (dir > 0) {
                s_deauth_channel = (uint8_t)(s_deauth_channel % 14u + 1u);
            } else {
                s_deauth_channel = (uint8_t)((s_deauth_channel + 12u) % 14u + 1u);
            }
            AKN_LOGI("node", "deauth channel %u", (unsigned)s_deauth_channel);
            return true;
        case ROW_D_DURATION: {
            size_t n = sizeof k_deauth_durations_ms / sizeof k_deauth_durations_ms[0];
            s_deauth_dur_sel =
                dir > 0 ? (s_deauth_dur_sel + 1u) % n : (s_deauth_dur_sel + n - 1u) % n;
            AKN_LOGI("node", "deauth duration %u",
                     (unsigned)k_deauth_durations_ms[s_deauth_dur_sel]);
            return true;
        }
        default:
            return false;
    }
}

static void activate_deauth_row(void)
{
    switch (s_setup_row) {
        case ROW_D_TARGET:
        case ROW_D_CHANNEL:
        case ROW_D_DURATION:
            if (adjust_deauth_row(1)) {
                invalidate_all();
                akn_buzzer_click();
            }
            return;
        case ROW_D_BSSID:
            editor_open(EDIT_BSSID);
            return;
        case ROW_D_CLIENT:
            editor_open(EDIT_CLIENT);
            return;
        case ROW_D_START:
            ask_deauth();
            return;
        case ROW_D_COUNT:
            return;
    }
}

static bool adjust_beacon_row(int dir)
{
    switch (s_setup_row) {
        case ROW_B_CHANNEL:
            if (dir > 0) {
                s_beacon_channel = (uint8_t)(s_beacon_channel % 14u + 1u);
            } else {
                s_beacon_channel = (uint8_t)((s_beacon_channel + 12u) % 14u + 1u);
            }
            AKN_LOGI("node", "beacon channel %u", (unsigned)s_beacon_channel);
            return true;
        case ROW_B_INTERVAL: {
            size_t n = sizeof k_beacon_intervals_ms / sizeof k_beacon_intervals_ms[0];
            s_beacon_int_sel =
                dir > 0 ? (s_beacon_int_sel + 1u) % n : (s_beacon_int_sel + n - 1u) % n;
            AKN_LOGI("node", "beacon interval %u",
                     (unsigned)k_beacon_intervals_ms[s_beacon_int_sel]);
            return true;
        }
        case ROW_B_DURATION: {
            size_t n = sizeof k_beacon_durations_s / sizeof k_beacon_durations_s[0];
            s_beacon_dur_sel =
                dir > 0 ? (s_beacon_dur_sel + 1u) % n : (s_beacon_dur_sel + n - 1u) % n;
            AKN_LOGI("node", "beacon duration %u",
                     (unsigned)k_beacon_durations_s[s_beacon_dur_sel]);
            return true;
        }
        default:
            return false;
    }
}

static void activate_beacon_row(void)
{
    switch (s_setup_row) {
        case ROW_B_CHANNEL:
        case ROW_B_INTERVAL:
        case ROW_B_DURATION:
            if (adjust_beacon_row(1)) {
                invalidate_all();
                akn_buzzer_click();
            }
            return;
        case ROW_B_SSID:
            editor_open(EDIT_SSID);
            return;
        case ROW_B_START:
            ask_beacon();
            return;
        case ROW_B_COUNT:
            return;
    }
}

static bool adjust_ble_row(int dir)
{
    switch (s_setup_row) {
        case ROW_L_MODE: {
            size_t n = sizeof k_ble_mode_labels / sizeof k_ble_mode_labels[0];
            s_ble_mode_sel =
                dir > 0 ? (s_ble_mode_sel + 1u) % n : (s_ble_mode_sel + n - 1u) % n;
            AKN_LOGI("node", "ble adv mode %u", (unsigned)k_ble_adv_modes[s_ble_mode_sel]);
            return true;
        }
        case ROW_L_CHANNEL: {
            size_t n = sizeof k_ble_channels / sizeof k_ble_channels[0];
            s_ble_ch_sel = dir > 0 ? (s_ble_ch_sel + 1u) % n : (s_ble_ch_sel + n - 1u) % n;
            AKN_LOGI("node", "ble adv channel %u", (unsigned)k_ble_channels[s_ble_ch_sel]);
            return true;
        }
        case ROW_L_INTERVAL: {
            size_t n = sizeof k_ble_intervals_ms / sizeof k_ble_intervals_ms[0];
            s_ble_int_sel =
                dir > 0 ? (s_ble_int_sel + 1u) % n : (s_ble_int_sel + n - 1u) % n;
            AKN_LOGI("node", "ble adv interval %u",
                     (unsigned)k_ble_intervals_ms[s_ble_int_sel]);
            return true;
        }
        case ROW_L_DURATION: {
            size_t n = sizeof k_ble_durations_s / sizeof k_ble_durations_s[0];
            s_ble_dur_sel =
                dir > 0 ? (s_ble_dur_sel + 1u) % n : (s_ble_dur_sel + n - 1u) % n;
            AKN_LOGI("node", "ble adv duration %u", (unsigned)k_ble_durations_s[s_ble_dur_sel]);
            return true;
        }
        default:
            return false;
    }
}

static void activate_ble_row(void)
{
    switch (s_setup_row) {
        case ROW_L_MODE:
        case ROW_L_CHANNEL:
        case ROW_L_INTERVAL:
        case ROW_L_DURATION:
            if (adjust_ble_row(1)) {
                invalidate_all();
                akn_buzzer_click();
            }
            return;
        case ROW_L_START:
            ask_ble_adv();
            return;
        case ROW_L_COUNT:
            return;
    }
}

static void running_stop_key(void)
{
    uint64_t now = akn_hal_now_us();
    if (s_op == OP_DEAUTH) {
        if (node_link_stop(&s_link, now)) {
            AKN_LOGI("node", "deauth abort");
        }
        app_step();
        return;
    }
    if (s_op == OP_BEACON) {
        if (s_link.state == NODE_LINK_STATE_BEACON_ACTIVE) {
            akn_err_t err = node_link_beacon_stop(&s_link, now);
            if (err == AKN_OK) {
                AKN_LOGI("node", "beacon stop requested");
                invalidate_all();
            }
        } else if (s_link.state == NODE_LINK_STATE_BEACON_START) {
            if (node_link_stop(&s_link, now)) {
                AKN_LOGI("node", "beacon abort");
            }
            app_step();
        }
        return;
    }
    if (s_op == OP_PMKID) {
        if (s_link.state == NODE_LINK_STATE_PMKID_RUNNING) {
            akn_err_t err = node_link_pmkid_stop(&s_link, now);
            if (err == AKN_OK) {
                AKN_LOGI("node", "pmkid stop requested");
                invalidate_all();
            }
        } else if (s_link.state == NODE_LINK_STATE_PMKID_START) {
            if (node_link_stop(&s_link, now)) {
                AKN_LOGI("node", "pmkid abort");
            }
            app_step();
        }
        return;
    }
    if (s_op == OP_BLE_ADV) {
        if (s_link.state == NODE_LINK_STATE_BLE_ADV_ACTIVE) {
            akn_err_t err = node_link_ble_adv_stop(&s_link, now);
            if (err == AKN_OK) {
                AKN_LOGI("node", "ble adv stop requested");
                invalidate_all();
            }
        } else if (s_link.state == NODE_LINK_STATE_BLE_ADV_START) {
            if (node_link_stop(&s_link, now)) {
                AKN_LOGI("node", "ble adv abort");
            }
            app_step();
        }
        return;
    }
    if (s_op != OP_NONE) {
        if (node_link_stop(&s_link, now)) {
            AKN_LOGI("node", "%s abort", op_name(s_op));
        }
        app_step();
    }
}

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        app_step();
        return true;
    }
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    if (s_mode == MODE_EDIT) {
        return edit_event(e);
    }
    const bool press_or_repeat =
        e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    const bool short_press = e->key.action == AKN_KEY_SHORT;
    const akn_key_t key = (akn_key_t)e->key.key;

    switch (s_mode) {
        case MODE_WARN:
            if (short_press && key == AKN_KEY_OK) {
                open_link();
            } else if (short_press && key == AKN_KEY_BACK) {
                return false;
            }
            return true;
        case MODE_HOME:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
                size_t rows = 1u + node_total();
                if (rows > 0u) {
                    size_t step = key == AKN_KEY_DOWN ? 1u : rows - 1u;
                    s_home_sel = (s_home_sel + step) % rows;
                    invalidate_all();
                    akn_buzzer_click();
                }
            } else if (short_press && key == AKN_KEY_OK) {
                if (s_home_sel == 0u) {
                    start_discover();
                } else {
                    const node_link_node_t *n = node_by_index(s_home_sel - 1u);
                    if (n != NULL) {
                        s_node_id = n->node_id;
                        s_cmd_sel = 0u;
                        s_mode = MODE_CMD;
                        AKN_LOGI("node", "select node=%u", (unsigned)s_node_id);
                        invalidate_all();
                        akn_buzzer_click();
                    }
                }
            } else if (short_press && key == AKN_KEY_BACK) {
                return false;
            }
            return true;
        case MODE_DISCOVERING:
            if (short_press && key == AKN_KEY_BACK) {
                if (node_link_stop(&s_link, akn_hal_now_us())) {
                    AKN_LOGI("node", "discover abort");
                }
                app_step();
            }
            return true;
        case MODE_CMD:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
                size_t step = key == AKN_KEY_DOWN ? 1u : CMD_COUNT - 1u;
                s_cmd_sel = (s_cmd_sel + step) % CMD_COUNT;
                invalidate_all();
                akn_buzzer_click();
            } else if (short_press && key == AKN_KEY_OK) {
                switch (s_cmd_sel) {
                    case 0u:
                        start_ping();
                        break;
                    case 1u:
                        start_status();
                        break;
                    case 2u:
                        start_scan();
                        break;
                    case 3u:
                        s_setup_row = 0u;
                        s_mode = MODE_DEAUTH_SETUP;
                        invalidate_all();
                        akn_buzzer_click();
                        break;
                    case 4u:
                        s_setup_row = 0u;
                        s_mode = MODE_BEACON_SETUP;
                        invalidate_all();
                        akn_buzzer_click();
                        break;
                    case 5u:
                        start_ble_scan();
                        break;
                    case 6u:
                        s_setup_row = 0u;
                        s_mode = MODE_BLE_SETUP;
                        invalidate_all();
                        akn_buzzer_click();
                        break;
                    case 7u:
                        s_setup_row = 0u;
                        s_pmkid_channel = pmkid_channel_default();
                        s_mode = MODE_PMKID_SETUP;
                        AKN_LOGI("node", "pmkid setup ch=%u dur=%u",
                                 (unsigned)s_pmkid_channel,
                                 (unsigned)k_pmkid_durations_s[s_pmkid_dur_sel]);
                        invalidate_all();
                        akn_buzzer_click();
                        break;
                    case 8u:
                        start_nfc_read();
                        break;
                    case 9u:
                        start_ir_capture();
                        break;
                    case 10u:
                        open_ir_send_setup();
                        break;
                    default:
                        break;
                }
            } else if (short_press && key == AKN_KEY_BACK) {
                s_home_sel = 1u + node_index_of(s_node_id);
                if (s_home_sel >= 1u + node_total()) {
                    s_home_sel = 0u;
                }
                s_mode = MODE_HOME;
                invalidate_all();
            }
            return true;
        case MODE_RUNNING:
            if (short_press && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
                running_stop_key();
            }
            return true;
        case MODE_RESULT:
            if (short_press && (key == AKN_KEY_OK || key == AKN_KEY_BACK)) {
                s_cmd_sel = 0u;
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_SCAN:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat &&
                s_link.scan.count > 0u) {
                size_t n = s_link.scan.count;
                s_scan_sel = key == AKN_KEY_DOWN ? (s_scan_sel + 1u) % n
                                                 : (s_scan_sel + n - 1u) % n;
                if (s_scan_sel < s_scan_top) {
                    s_scan_top = s_scan_sel;
                } else if (s_scan_sel >= s_scan_top + LIST_AP_VISIBLE) {
                    s_scan_top = s_scan_sel - (LIST_AP_VISIBLE - 1u);
                }
                invalidate_all();
                akn_buzzer_click();
            } else if (short_press && (key == AKN_KEY_OK || key == AKN_KEY_BACK)) {
                s_cmd_sel = 0u;
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_DEAUTH_SETUP:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
                size_t step = key == AKN_KEY_DOWN ? 1u : ROW_D_COUNT - 1u;
                s_setup_row = (s_setup_row + step) % ROW_D_COUNT;
                invalidate_all();
                akn_buzzer_click();
            } else if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && press_or_repeat) {
                if (adjust_deauth_row(key == AKN_KEY_RIGHT ? 1 : -1)) {
                    invalidate_all();
                    akn_buzzer_click();
                } else {
                    akn_buzzer_reject();
                }
            } else if (short_press && key == AKN_KEY_OK) {
                activate_deauth_row();
            } else if (short_press && key == AKN_KEY_BACK) {
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_BEACON_SETUP:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
                size_t step = key == AKN_KEY_DOWN ? 1u : ROW_B_COUNT - 1u;
                s_setup_row = (s_setup_row + step) % ROW_B_COUNT;
                invalidate_all();
                akn_buzzer_click();
            } else if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && press_or_repeat) {
                if (adjust_beacon_row(key == AKN_KEY_RIGHT ? 1 : -1)) {
                    invalidate_all();
                    akn_buzzer_click();
                } else {
                    akn_buzzer_reject();
                }
            } else if (short_press && key == AKN_KEY_OK) {
                activate_beacon_row();
            } else if (short_press && key == AKN_KEY_BACK) {
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_BLE_SCAN:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat &&
                s_link.ble_scan.count > 0u) {
                size_t n = s_link.ble_scan.count;
                s_ble_sel = key == AKN_KEY_DOWN ? (s_ble_sel + 1u) % n
                                                : (s_ble_sel + n - 1u) % n;
                if (s_ble_sel < s_ble_top) {
                    s_ble_top = s_ble_sel;
                } else if (s_ble_sel >= s_ble_top + LIST_BLE_VISIBLE) {
                    s_ble_top = s_ble_sel - (LIST_BLE_VISIBLE - 1u);
                }
                invalidate_all();
                akn_buzzer_click();
            } else if (short_press && key == AKN_KEY_OK) {
                if (s_link.ble_scan.count > 0u) {
                    s_mode = MODE_BLE_DETAIL;
                    invalidate_all();
                    akn_buzzer_click();
                }
            } else if (short_press && key == AKN_KEY_BACK) {
                s_cmd_sel = 0u;
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_BLE_DETAIL:
            if (short_press && (key == AKN_KEY_OK || key == AKN_KEY_BACK)) {
                s_mode = MODE_BLE_SCAN;
                invalidate_all();
            }
            return true;
        case MODE_BLE_SETUP:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
                size_t step = key == AKN_KEY_DOWN ? 1u : ROW_L_COUNT - 1u;
                s_setup_row = (s_setup_row + step) % ROW_L_COUNT;
                invalidate_all();
                akn_buzzer_click();
            } else if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && press_or_repeat) {
                if (adjust_ble_row(key == AKN_KEY_RIGHT ? 1 : -1)) {
                    invalidate_all();
                    akn_buzzer_click();
                } else {
                    akn_buzzer_reject();
                }
            } else if (short_press && key == AKN_KEY_OK) {
                activate_ble_row();
            } else if (short_press && key == AKN_KEY_BACK) {
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_PMKID_SETUP:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
                size_t step = key == AKN_KEY_DOWN ? 1u : ROW_P_COUNT - 1u;
                s_setup_row = (s_setup_row + step) % ROW_P_COUNT;
                invalidate_all();
                akn_buzzer_click();
            } else if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && press_or_repeat) {
                if (adjust_pmkid_row(key == AKN_KEY_RIGHT ? 1 : -1)) {
                    invalidate_all();
                    akn_buzzer_click();
                } else {
                    akn_buzzer_reject();
                }
            } else if (short_press && key == AKN_KEY_OK) {
                activate_pmkid_row();
            } else if (short_press && key == AKN_KEY_BACK) {
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_PMKID_RESULT:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat &&
                s_link.pmkid.count > PMKID_VISIBLE_FINDINGS) {
                size_t max_top = (size_t)s_link.pmkid.count - PMKID_VISIBLE_FINDINGS;
                if (key == AKN_KEY_DOWN) {
                    s_pmkid_top = s_pmkid_top < max_top ? s_pmkid_top + 1u : 0u;
                } else {
                    s_pmkid_top = s_pmkid_top > 0u ? s_pmkid_top - 1u : max_top;
                }
                invalidate_all();
                akn_buzzer_click();
            } else if (short_press && key == AKN_KEY_OK) {
                pmkid_save_action();
            } else if (short_press && key == AKN_KEY_BACK) {
                s_cmd_sel = 0u;
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_PMKID_SAVED:
            if (short_press && (key == AKN_KEY_OK || key == AKN_KEY_BACK)) {
                s_cmd_sel = 0u;
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_IR_SEND_SETUP:
            if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && press_or_repeat) {
                size_t step = key == AKN_KEY_DOWN ? 1u : ROW_S_COUNT - 1u;
                s_setup_row = (s_setup_row + step) % ROW_S_COUNT;
                invalidate_all();
                akn_buzzer_click();
            } else if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && press_or_repeat) {
                if (s_setup_row == ROW_S_REPEATS) {
                    s_ir_repeat_sel =
                        key == AKN_KEY_RIGHT
                            ? (s_ir_repeat_sel + 1u) % NODE_PROTO_IR_MAX_REPEATS
                            : (s_ir_repeat_sel + NODE_PROTO_IR_MAX_REPEATS - 1u) %
                                  NODE_PROTO_IR_MAX_REPEATS;
                    AKN_LOGI("node", "ir send repeats %u",
                             (unsigned)(s_ir_repeat_sel + 1u));
                    invalidate_all();
                    akn_buzzer_click();
                } else {
                    akn_buzzer_reject();
                }
            } else if (short_press && key == AKN_KEY_OK) {
                activate_ir_send_row();
            } else if (short_press && key == AKN_KEY_BACK) {
                s_cmd_sel = 0u;
                s_mode = MODE_CMD;
                invalidate_all();
            }
            return true;
        case MODE_EDIT:
            return edit_event(e);
    }
    return true;
}

/* ---- app lifecycle ----------------------------------------------------------------------- */

static akn_err_t app_send(void *ctx, const uint8_t *dst_mac, const uint8_t *frame, size_t len)
{
    (void)ctx;
    return akn_node_link_send(dst_mac, frame, len);
}

static akn_err_t app_on_start(void **state)
{
    (void)state;
    memset(&s_link, 0, sizeof s_link);
    node_link_init(&s_link, app_send, NULL);
    s_screen = (akn_screen_t){
        .name = "Node: Link",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    s_mode = MODE_WARN;
    s_edit_origin = MODE_WARN;
    s_port_open = false;
    s_tick_started = false;
    s_op = OP_NONE;
    s_home_sel = 0u;
    s_cmd_sel = 0u;
    s_scan_sel = 0u;
    s_scan_top = 0u;
    s_node_id = 0u;
    s_setup_row = 0u;
    s_deauth_broadcast = true;
    (void)snprintf(s_bssid, sizeof s_bssid, DEAUTH_BSSID_DEFAULT);
    (void)snprintf(s_client, sizeof s_client, DEAUTH_CLIENT_DEFAULT);
    s_deauth_channel = DEAUTH_CHANNEL_DEFAULT;
    s_deauth_dur_sel = DEAUTH_DURATION_DEFAULT;
    (void)snprintf(s_ssid, sizeof s_ssid, BEACON_SSID_DEFAULT);
    s_ssid_len = (uint8_t)strlen(BEACON_SSID_DEFAULT);
    s_beacon_channel = BEACON_CHANNEL_DEFAULT;
    s_beacon_int_sel = BEACON_INTERVAL_DEFAULT;
    s_beacon_dur_sel = BEACON_DURATION_DEFAULT;
    s_ble_sel = 0u;
    s_ble_top = 0u;
    s_ble_mode_sel = BLE_MODE_DEFAULT;
    s_ble_ch_sel = BLE_CHANNEL_SEL_DEFAULT;
    s_ble_int_sel = BLE_INTERVAL_SEL_DEFAULT;
    s_ble_dur_sel = BLE_DURATION_SEL_DEFAULT;
    s_pmkid_channel = PMKID_CHANNEL_DEFAULT;
    s_pmkid_dur_sel = PMKID_DURATION_SEL_DEFAULT;
    s_pmkid_tuned = false;
    s_pmkid_top = 0u;
    s_pmkid_saved_path[0] = '\0';
    s_pmkid_saved_count = 0u;
    memset(&s_last_ir_capture, 0, sizeof s_last_ir_capture);
    s_has_ir_capture = false;
    s_ir_repeat_sel = IR_REPEATS_DEFAULT - 1u;
    memset(&s_pending_ir_send, 0, sizeof s_pending_ir_send);
    memset(&s_last_ir_send_cfg, 0, sizeof s_last_ir_send_cfg);
    s_edit_field = EDIT_NONE;
    s_edit_len = 0u;
    s_edit_cursor = 0u;
    s_edit_max = 0u;
    s_res_count = 0u;
    s_res_color = AKN_THEME_FG;
    s_tick_started = node_tick_start() == AKN_OK;
    AKN_LOGI("node", "start");
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    uint64_t now = akn_hal_now_us();
    if (node_link_busy(&s_link)) {
        node_link_state_t st = s_link.state;
        bool node_active = st == NODE_LINK_STATE_DEAUTH || st == NODE_LINK_STATE_BEACON_START ||
                           st == NODE_LINK_STATE_BEACON_ACTIVE ||
                           st == NODE_LINK_STATE_BEACON_STOP ||
                           st == NODE_LINK_STATE_BLE_ADV_START ||
                           st == NODE_LINK_STATE_BLE_ADV_ACTIVE ||
                           st == NODE_LINK_STATE_BLE_ADV_STOP ||
                           st == NODE_LINK_STATE_PMKID_START ||
                           st == NODE_LINK_STATE_PMKID_RUNNING ||
                           st == NODE_LINK_STATE_PMKID_STOP;
        if (node_active) {
            AKN_LOGI("node", "exit: node keeps running; radio released (state=%s)",
                     node_link_state_str(st));
        } else {
            AKN_LOGI("node", "exit: radio released (state=%s)", node_link_state_str(st));
        }
        (void)node_link_stop(&s_link, now);
    }
    if (s_tick_started) {
        node_tick_stop();
        s_tick_started = false;
    }
    if (s_port_open) {
        akn_node_link_close();
        s_port_open = false;
    }
    s_op = OP_NONE;
    AKN_LOGI("node", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_node = {
    .id = "node",
    .title = "Node: Link",
    .category = "Network",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0, /* always available on the ESP32-S3 (ADR-0030) */
};

