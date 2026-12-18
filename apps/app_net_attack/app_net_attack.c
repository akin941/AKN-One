/*
 * app_net_attack.c — Net: ARP Spoof (TASKS.md AKN-0022, ADR-0071,
 * SECURITY_SCOPE §3.2/§4.2). Flow: lab-authorisation warning screen (OK to
 * accept, BACK to leave), channel picker (survey APs plus a manual 1..14
 * channel), setup (victim IP/MAC, gateway IP/MAC, attacker MAC, mode
 * poison-only/forward, interval 0.5-5 s, duration 5-60 s), explicit
 * confirmation naming the targets/mode/parameters and
 * "authorised lab network only", running screen (mode, channel, poison
 * sent/errors, RX, forwarded, remaining time, "BACK stops and restores"),
 * and a result screen reporting the restore outcome (ok/err). Stop, duration
 * end or app exit sends restore frames (real victim/gateway mappings),
 * closes the radio and stops the tick; nothing starts at boot and no state
 * persists. Console logs carry counts, channel and state labels only, never
 * an IP or MAC address.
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
#include "akn_net_attack_port.h"
#include "arp_tick.h"
#include "gfx_font.h"
#include "net_arp.h"
#include "net_l2.h"
#include "survey.h"
#include "ui_dialog.h"

#define CHAN_ROW_H 30
#define EDIT_CAP   20u
#define RX_BATCH   8u

typedef enum {
    MODE_WARN = 0,
    MODE_CHANNEL,
    MODE_SETUP,
    MODE_EDIT,
    MODE_RUNNING,
    MODE_RESULT,
} app_mode_t;

typedef enum {
    ROW_VICTIM_IP = 0,
    ROW_VICTIM_MAC,
    ROW_GATEWAY_IP,
    ROW_GATEWAY_MAC,
    ROW_ATTACKER_MAC,
    ROW_MODE,
    ROW_INTERVAL,
    ROW_DURATION,
    ROW_START,
    ROW_COUNT,
} setup_row_t;

typedef enum {
    EDIT_NONE = 0,
    EDIT_VICTIM_IP,
    EDIT_VICTIM_MAC,
    EDIT_GATEWAY_IP,
    EDIT_GATEWAY_MAC,
    EDIT_ATTACKER_MAC,
} edit_field_t;

typedef struct {
    bool manual;
    uint8_t channel;
    uint8_t bssid[6];
    uint8_t ssid[WIFI_AP_SSID_MAX];
    uint8_t ssid_len;
} chan_entry_t;

static const uint16_t k_intervals_ms[] = {500u, 1000u, 2000u, 5000u};
static const uint16_t k_durations_s[] = {5u, 10u, 30u, 60u};
#define INTERVAL_DEFAULT 1u /* 1 s */
#define DURATION_DEFAULT 1u /* 10 s */
#define WARN_LINES       7u

static akn_screen_t s_screen;
static app_mode_t s_mode;
static bool s_wifi_started;
static bool s_running;

/* Survey snapshot (PSRAM, linker.lf) and bounded channel list. */
static wifi_survey_t s_survey;
static EXT_RAM_BSS_ATTR chan_entry_t s_chan_entries[WIFI_SURVEY_MAX_AP + 1u];
static size_t s_chan_count;
static size_t s_chan_sel;
static size_t s_chan_top;
static uint8_t s_channel = 6u;

/* Setup state. */
static size_t s_setup_row;
static size_t s_mode_sel; /* 0 poison-only, 1 forward */
static size_t s_interval_sel;
static size_t s_duration_sel;
static char s_victim_ip[16] = "192.168.1.100";
static char s_victim_mac[18] = "aa:bb:cc:dd:ee:01";
static char s_gateway_ip[16] = "192.168.1.1";
static char s_gateway_mac[18] = "00:11:22:33:44:55";
static char s_attacker_mac[18] = "02:00:00:00:00:01";

/* Editor state. */
static edit_field_t s_edit_field;
static char s_edit_buf[EDIT_CAP];
static uint8_t s_edit_len;
static uint8_t s_edit_cursor;
static uint8_t s_edit_max;

static EXT_RAM_BSS_ATTR net_arp_cfg_t s_pending_cfg;
static EXT_RAM_BSS_ATTR net_arp_ctrl_t s_ctrl;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;
/* RX staging frame for the UI task's poll loop: ~2.3 kB off the UI stack (PSRAM). */
static EXT_RAM_BSS_ATTR akn_net_attack_rx_frame_t s_rx_frame;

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

static void refresh_tx_stats(void)
{
    akn_net_attack_port_stats_t st;
    akn_net_attack_port_stats(&st);
    s_tx_ok = st.tx_ok;
    s_tx_err = st.tx_err;
}

static void mac_text(const uint8_t mac[6], char *out, size_t n)
{
    net_arp_mac_format(mac, out, n);
}

static void ssid_text(const chan_entry_t *e, char *out, size_t n)
{
    if (e->ssid_len == 0u) {
        (void)snprintf(out, n, "(hidden)");
        return;
    }
    size_t o = 0;
    for (uint8_t i = 0; i < e->ssid_len && o + 1u < n; i++) {
        uint8_t c = e->ssid[i];
        out[o++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '.';
    }
    out[o] = '\0';
}

static void interval_text(uint16_t ms, char *out, size_t n)
{
    if (ms % 1000u == 0u) {
        (void)snprintf(out, n, "%us", (unsigned)(ms / 1000u));
    } else {
        (void)snprintf(out, n, "%ums", (unsigned)ms);
    }
}

static void tenths_text(uint32_t ms, char *out, size_t n)
{
    (void)snprintf(out, n, "%lu.%lu", (unsigned long)(ms / 1000u),
                   (unsigned long)((ms % 1000u) / 100u));
}

static const char *mode_value(void)
{
    return s_mode_sel == 0u ? "poison" : "forward";
}

static const char *mode_cfg_str(void)
{
    return s_pending_cfg.mode == NET_ARP_MODE_FORWARD ? "forward" : "poison-only";
}

/* ---- channel list ------------------------------------------------------------------------ */

static void chan_refresh(void)
{
    akn_wifi_survey_copy(&s_survey);
    size_t count = 0u;
    size_t n = survey_ap_count(&s_survey);
    for (size_t i = 0; i < n && count < WIFI_SURVEY_MAX_AP; i++) {
        const wifi_ap_t *ap = survey_ap_at(&s_survey, i);
        if (ap == NULL || ap->channel < 1u || ap->channel > 14u) {
            continue;
        }
        chan_entry_t *e = &s_chan_entries[count++];
        memset(e, 0, sizeof(*e));
        e->manual = false;
        e->channel = ap->channel;
        memcpy(e->bssid, ap->bssid, 6u);
        uint8_t slen = ap->ssid_len <= WIFI_AP_SSID_MAX ? ap->ssid_len : (uint8_t)WIFI_AP_SSID_MAX;
        memcpy(e->ssid, ap->ssid, slen);
        e->ssid_len = slen;
    }
    if (count < WIFI_SURVEY_MAX_AP + 1u) {
        chan_entry_t *m = &s_chan_entries[count++];
        memset(m, 0, sizeof(*m));
        m->manual = true;
        m->channel = s_channel >= 1u && s_channel <= 14u ? s_channel : 6u;
    }
    s_chan_count = count;
    if (s_chan_sel >= s_chan_count) {
        s_chan_sel = s_chan_count > 0u ? s_chan_count - 1u : 0u;
    }
    s_chan_top = 0u;
}

static size_t chan_rows_visible(void)
{
    gfx_rect_t c = akn_ui_content_rect();
    int16_t avail = (int16_t)(c.h - 16 - 14);
    if (avail < CHAN_ROW_H) {
        return 1u;
    }
    return (size_t)(avail / CHAN_ROW_H);
}

static int16_t chan_cols(bool overflow)
{
    gfx_rect_t c = akn_ui_content_rect();
    int16_t w = (int16_t)(c.w - 2 * AKN_THEME_TEXT_X - (overflow ? AKN_THEME_SCROLLBAR_W : 0));
    return (int16_t)(w / gfx_font_mono10.w);
}

static void chan_select(size_t want)
{
    if (s_chan_count == 0u) {
        return;
    }
    if (want >= s_chan_count) {
        want = s_chan_count - 1u;
    }
    s_chan_sel = want;
    size_t rows = chan_rows_visible();
    if (s_chan_sel < s_chan_top) {
        s_chan_top = s_chan_sel;
    } else if (s_chan_sel >= s_chan_top + rows) {
        s_chan_top = s_chan_sel + 1u - rows;
    }
    invalidate_all();
    akn_buzzer_click();
}

static void chan_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(c.y + 4), "Select channel",
                   AKN_THEME_ACCENT, AKN_THEME_BG, true);

    bool overflow = s_chan_count > chan_rows_visible();
    int16_t cols = chan_cols(overflow);
    size_t rows = chan_rows_visible();
    for (size_t i = 0; i < rows && s_chan_top + i < s_chan_count; i++) {
        size_t idx = s_chan_top + i;
        const chan_entry_t *e = &s_chan_entries[idx];
        bool selected = idx == s_chan_sel;
        uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        int16_t y = (int16_t)(c.y + 16 + (int16_t)i * CHAN_ROW_H);
        if (selected) {
            gfx_fill(s,
                     (gfx_rect_t){c.x, y, (int16_t)(c.w - (overflow ? AKN_THEME_SCROLLBAR_W : 0)),
                                  CHAN_ROW_H},
                     bg);
        }
        int16_t tx = (int16_t)(c.x + AKN_THEME_TEXT_X);
        char line[96];
        if (e->manual) {
            (void)snprintf(line, sizeof line, "Manual ch=%u", (unsigned)e->channel);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, tx, y, line, fg, bg, true);
            (void)snprintf(line, sizeof line, "LEFT/RIGHT changes");
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 10), line, fg, bg, true);
        } else {
            char ssid[WIFI_AP_SSID_MAX + 1u];
            ssid_text(e, ssid, sizeof ssid);
            (void)snprintf(line, sizeof line, "AP %u %s ch=%u", (unsigned)(idx + 1u), ssid,
                           (unsigned)e->channel);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, tx, y, line, fg, bg, true);
            char mac[20];
            mac_text(e->bssid, mac, sizeof mac);
            (void)snprintf(line, sizeof line, "%s", mac);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 10), line, fg, bg, true);
            (void)snprintf(line, sizeof line, "channel %u", (unsigned)e->channel);
            fit_ascii(line, cols);
            (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 20), line, fg, bg, true);
        }
    }
    if (overflow) {
        gfx_rect_t track = {(int16_t)(c.x + c.w - AKN_THEME_SCROLLBAR_W), c.y,
                            AKN_THEME_SCROLLBAR_W, c.h};
        gfx_fill(s, track, AKN_THEME_SCROLL_BAR);
        int32_t thumb_h = (int32_t)c.h * (int32_t)rows / (int32_t)s_chan_count;
        int32_t thumb_y = (int32_t)c.h * (int32_t)s_chan_top / (int32_t)s_chan_count;
        gfx_fill(s,
                 (gfx_rect_t){track.x, (int16_t)(c.y + thumb_y), AKN_THEME_SCROLLBAR_W,
                              (int16_t)(thumb_h < 4 ? 4 : thumb_h)},
                 AKN_THEME_SCROLL_THUMB);
    }
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X,
                   (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), "OK: select  BACK: warning",
                   AKN_THEME_FG, AKN_THEME_BG, true);
}

/* ---- warning screen ---------------------------------------------------------------------- */

static void warn_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    static const char *const k_lines[WARN_LINES] = {
        "ARP spoof (raw 802.11 L2)",    "authorised lab network only",
        "Owned lab AP/devices only.",   "No stealth: frames are visible.",
        "No autorun: confirmed start.", "BACK stops and restores.",
        "OK: accept   BACK: exit",
    };
    int16_t y = (int16_t)(c.y + 4);
    for (size_t i = 0; i < WARN_LINES; i++) {
        uint16_t fg = i == 1u ? AKN_THEME_ACTIVE : (i == 6u ? AKN_THEME_ACCENT : AKN_THEME_FG);
        char line[48];
        (void)snprintf(line, sizeof line, "%s", k_lines[i]);
        fit_ascii(line, (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w));
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y, line, fg, AKN_THEME_BG, true);
        y = (int16_t)(y + 14);
    }
}

/* ---- editor ------------------------------------------------------------------------------ */

static const char *field_token(edit_field_t f)
{
    switch (f) {
        case EDIT_VICTIM_IP:
            return "victim ip";
        case EDIT_VICTIM_MAC:
            return "victim mac";
        case EDIT_GATEWAY_IP:
            return "gateway ip";
        case EDIT_GATEWAY_MAC:
            return "gateway mac";
        case EDIT_ATTACKER_MAC:
            return "attacker mac";
        case EDIT_NONE:
            break;
    }
    return "field";
}

static const char *field_alphabet(edit_field_t f)
{
    switch (f) {
        case EDIT_VICTIM_IP:
        case EDIT_GATEWAY_IP:
            return "0123456789.";
        case EDIT_VICTIM_MAC:
        case EDIT_GATEWAY_MAC:
        case EDIT_ATTACKER_MAC:
            return "0123456789abcdef:";
        case EDIT_NONE:
            break;
    }
    return "0123456789abcdef:";
}

static char *field_buf(edit_field_t f, size_t *cap)
{
    *cap = 15u;
    switch (f) {
        case EDIT_VICTIM_IP:
            return s_victim_ip;
        case EDIT_VICTIM_MAC:
            *cap = 17u;
            return s_victim_mac;
        case EDIT_GATEWAY_IP:
            return s_gateway_ip;
        case EDIT_GATEWAY_MAC:
            *cap = 17u;
            return s_gateway_mac;
        case EDIT_ATTACKER_MAC:
            *cap = 17u;
            return s_attacker_mac;
        case EDIT_NONE:
            break;
    }
    return s_victim_ip;
}

static const char *field_title(edit_field_t f)
{
    switch (f) {
        case EDIT_VICTIM_IP:
            return "Victim IP";
        case EDIT_VICTIM_MAC:
            return "Victim MAC";
        case EDIT_GATEWAY_IP:
            return "Gateway IP";
        case EDIT_GATEWAY_MAC:
            return "Gateway MAC";
        case EDIT_ATTACKER_MAC:
            return "Attacker MAC";
        case EDIT_NONE:
            break;
    }
    return "";
}

static void editor_open(edit_field_t field)
{
    size_t cap = 0u;
    char *buf = field_buf(field, &cap);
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
    s_mode = MODE_EDIT;
    AKN_LOGI("arpspoof", "edit %s", field_token(field));
    invalidate_all();
}

static int alphabet_index(const char *alpha, char c)
{
    size_t n = strlen(alpha);
    for (size_t i = 0; i < n; i++) {
        if (alpha[i] == c) {
            return (int)i;
        }
    }
    return -1;
}

static bool editor_adjust(int dir)
{
    const char *alpha = field_alphabet(s_edit_field);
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
    const char *alpha = field_alphabet(s_edit_field);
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
    char *buf = field_buf(s_edit_field, &cap);
    size_t len = s_edit_len;
    if (len > cap) {
        len = cap;
    }
    memcpy(buf, s_edit_buf, len);
    buf[len] = '\0';
    AKN_LOGI("arpspoof", "%s len=%u", field_token(s_edit_field), (unsigned)s_edit_len);
    s_mode = MODE_SETUP;
    s_edit_field = EDIT_NONE;
    invalidate_all();
    akn_buzzer_click();
}

static void editor_render(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    char line[64];
    char disp[64];
    (void)snprintf(line, sizeof line, "%s", field_title(s_edit_field));
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_ACCENT, AKN_THEME_BG, true);
    y = (int16_t)(y + 14);
    editor_display(disp, sizeof disp);
    (void)gfx_text(s, &gfx_font_mono10, x, y, disp, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 16);
    (void)snprintf(line, sizeof line, "len %u/%u", (unsigned)s_edit_len, (unsigned)s_edit_max);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2),
                   "UP/DN char LEFT/RT pos", AKN_THEME_FG, AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(c.y + c.h - 2 * gfx_font_mono10.h - 4),
                   "OK add/del BACK done", AKN_THEME_FG, AKN_THEME_BG, true);
}

/* ---- setup ------------------------------------------------------------------------------- */

static const char *setup_value(size_t row)
{
    switch (row) {
        case ROW_VICTIM_IP:
            return s_victim_ip;
        case ROW_VICTIM_MAC:
            return s_victim_mac;
        case ROW_GATEWAY_IP:
            return s_gateway_ip;
        case ROW_GATEWAY_MAC:
            return s_gateway_mac;
        case ROW_ATTACKER_MAC:
            return s_attacker_mac;
        case ROW_MODE:
            return mode_value();
        case ROW_INTERVAL: {
            static char iv[8];
            interval_text(k_intervals_ms[s_interval_sel], iv, sizeof iv);
            return iv;
        }
        case ROW_DURATION: {
            static char dv[8];
            (void)snprintf(dv, sizeof dv, "%us", (unsigned)k_durations_s[s_duration_sel]);
            return dv;
        }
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
    static const char *const k_labels[ROW_COUNT] = {
        "Vict IP", "Vict MAC", "Gw IP",    "Gw MAC", "Atk MAC",
        "Mode",    "Interval", "Duration", "Start",
    };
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
}

static bool row_adjust(size_t row, int dir)
{
    switch (row) {
        case ROW_MODE:
            s_mode_sel = s_mode_sel == 0u ? 1u : 0u;
            AKN_LOGI("arpspoof", "mode %s", s_mode_sel == 0u ? "poison-only" : "forward");
            return true;
        case ROW_INTERVAL: {
            size_t n = sizeof k_intervals_ms / sizeof k_intervals_ms[0];
            s_interval_sel = dir > 0 ? (s_interval_sel + 1u) % n : (s_interval_sel + n - 1u) % n;
            AKN_LOGI("arpspoof", "interval %u", (unsigned)k_intervals_ms[s_interval_sel]);
            return true;
        }
        case ROW_DURATION: {
            size_t n = sizeof k_durations_s / sizeof k_durations_s[0];
            s_duration_sel = dir > 0 ? (s_duration_sel + 1u) % n : (s_duration_sel + n - 1u) % n;
            AKN_LOGI("arpspoof", "duration %u", (unsigned)k_durations_s[s_duration_sel]);
            return true;
        }
        default:
            return false;
    }
}

static bool build_cfg(net_arp_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = s_mode_sel == 0u ? NET_ARP_MODE_POISON_ONLY : NET_ARP_MODE_FORWARD;
    if (!net_arp_ipv4_parse(s_victim_ip, &cfg->victim_ip) ||
        !net_arp_ipv4_parse(s_gateway_ip, &cfg->gateway_ip) ||
        !net_arp_mac_parse(s_victim_mac, cfg->victim_mac) ||
        !net_arp_mac_parse(s_gateway_mac, cfg->gateway_mac) ||
        !net_arp_mac_parse(s_attacker_mac, cfg->attacker_mac)) {
        return false;
    }
    cfg->channel = s_channel;
    cfg->interval_ms = k_intervals_ms[s_interval_sel];
    cfg->duration_ms = (uint32_t)k_durations_s[s_duration_sel] * 1000u;
    return true;
}

/* ---- run control ------------------------------------------------------------------------- */

static akn_err_t app_tx(void *ctx, const uint8_t *frame, size_t len)
{
    (void)ctx;
    return akn_net_attack_tx(frame, len);
}

static void finish_run(void)
{
    refresh_tx_stats();
    arp_tick_stop();
    akn_net_attack_close();
    s_running = false;
    s_mode = MODE_RESULT;
    AKN_LOGI("arpspoof",
             "stop reason=%s poison=%lu restore=%lu restore_ok=%u rx=%lu fwd=%lu fwd_err=%lu",
             net_arp_stop_reason_str(s_ctrl.stop_reason), (unsigned long)s_ctrl.poison_sent,
             (unsigned long)s_ctrl.restore_sent, s_ctrl.restore_ok ? 1u : 0u,
             (unsigned long)s_ctrl.rx_frames, (unsigned long)s_ctrl.forwarded,
             (unsigned long)s_ctrl.forward_errors);
    invalidate_all();
}

static void stop_user(void)
{
    if (!s_running) {
        return;
    }
    (void)net_arp_ctrl_stop_user(&s_ctrl, akn_hal_now_us(), app_tx, NULL);
    finish_run();
}

static void start_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("arpspoof", "start cancelled");
        return;
    }
    if (s_wifi_started) {
        akn_wifi_stop();
        s_wifi_started = false;
    }
    s_tx_ok = 0u;
    s_tx_err = 0u;
    akn_err_t err = akn_net_attack_open(s_pending_cfg.channel);
    if (err != AKN_OK) {
        AKN_LOGW("arpspoof", "radio open failed: %s", akn_err_str(err));
        alert_error("Radio error", "radio error", err);
        return;
    }
    err = akn_net_attack_monitor(1);
    if (err != AKN_OK) {
        akn_net_attack_close();
        AKN_LOGW("arpspoof", "monitor failed: %s", akn_err_str(err));
        alert_error("Radio error", "monitor error", err);
        return;
    }
    refresh_tx_stats();
    net_arp_ctrl_init(&s_ctrl);
    err = net_arp_ctrl_confirm(&s_ctrl, &s_pending_cfg);
    if (err != AKN_OK) {
        akn_net_attack_close();
        AKN_LOGW("arpspoof", "setup refused: %s", akn_err_str(err));
        alert_error("Invalid setup", "setup error", err);
        return;
    }
    err = net_arp_ctrl_start(&s_ctrl, akn_hal_now_us());
    if (err != AKN_OK) {
        akn_net_attack_close();
        AKN_LOGW("arpspoof", "start failed: %s", akn_err_str(err));
        alert_error("Start error", "start error", err);
        return;
    }
    err = arp_tick_start();
    if (err != AKN_OK) {
        (void)net_arp_ctrl_stop_user(&s_ctrl, akn_hal_now_us(), NULL, NULL);
        akn_net_attack_close();
        AKN_LOGW("arpspoof", "timer failed: %s", akn_err_str(err));
        alert_error("Timer error", "timer error", err);
        return;
    }
    s_running = true;
    s_mode = MODE_RUNNING;
    AKN_LOGI("arpspoof", "start mode=%s ch=%u interval=%u duration=%u",
             net_arp_mode_str(s_pending_cfg.mode), (unsigned)s_pending_cfg.channel,
             (unsigned)s_pending_cfg.interval_ms, (unsigned)s_pending_cfg.duration_ms);
    invalidate_all();
}

static void ask_start(void)
{
    net_arp_cfg_t cfg;
    char msg[160];
    if (!build_cfg(&cfg)) {
        AKN_LOGW("arpspoof", "confirm refused: bad fields");
        alert("Invalid setup", "Check IP and MAC fields.");
        return;
    }
    net_arp_ctrl_t tmp;
    net_arp_ctrl_init(&tmp);
    akn_err_t err = net_arp_ctrl_confirm(&tmp, &cfg);
    if (err != AKN_OK) {
        AKN_LOGW("arpspoof", "confirm refused: %s", akn_err_str(err));
        alert("Invalid setup", "Check targets and parameters.");
        return;
    }
    s_pending_cfg = cfg;
    char iv[8];
    interval_text(cfg.interval_ms, iv, sizeof iv);
    (void)snprintf(msg, sizeof msg, "ch=%u %s %s/%us\n%s %s\n%s %s\nauthorised lab network only",
                   (unsigned)cfg.channel, net_arp_mode_str(cfg.mode), iv,
                   (unsigned)(cfg.duration_ms / 1000u), s_victim_ip, s_victim_mac, s_gateway_ip,
                   s_gateway_mac);
    AKN_LOGI("arpspoof", "confirm mode=%s ch=%u interval=%u duration=%u",
             net_arp_mode_str(cfg.mode), (unsigned)cfg.channel, (unsigned)cfg.interval_ms,
             (unsigned)cfg.duration_ms);
    (void)akn_ui_dialog_confirm("Start ARP spoof?", msg, start_confirmed, NULL);
}

static void step_run(void)
{
    akn_err_t err = net_arp_ctrl_tick(&s_ctrl, akn_hal_now_us(), app_tx, NULL);
    if (s_ctrl.state != NET_ARP_STATE_RUNNING) {
        if (err != AKN_OK) {
            AKN_LOGW("arpspoof", "tx failed: %s", akn_err_str(err));
        }
        finish_run();
        return;
    }
    if (err != AKN_OK) {
        AKN_LOGW("arpspoof", "tick failed: %s", akn_err_str(err));
    }
    for (unsigned i = 0; i < RX_BATCH; i++) {
        if (!akn_net_attack_rx_poll(&s_rx_frame)) {
            break;
        }
        akn_err_t ferr = net_arp_ctrl_forward(&s_ctrl, s_rx_frame.data, s_rx_frame.len, app_tx, NULL);
        if (ferr != AKN_OK) {
            AKN_LOGW("arpspoof", "forward failed: %s", akn_err_str(ferr));
        }
    }
    refresh_tx_stats();
    invalidate_all();
}

/* ---- screens ----------------------------------------------------------------------------- */

static void draw_line(gfx_surface_t *s, int16_t x, int16_t y, int16_t cols, const char *text,
                      uint16_t fg)
{
    char line[96];
    (void)snprintf(line, sizeof line, "%s", text);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, fg, AKN_THEME_BG, true);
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
    char iv[8];
    char el[16];
    char rem[16];

    (void)snprintf(line, sizeof line, "MODE %s",
                   s_pending_cfg.mode == NET_ARP_MODE_FORWARD ? "FORWARD" : "POISON ONLY");
    draw_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    interval_text(s_pending_cfg.interval_ms, iv, sizeof iv);
    (void)snprintf(line, sizeof line, "ch=%u %s %s/%us", (unsigned)s_pending_cfg.channel,
                   mode_cfg_str(), iv, (unsigned)(s_pending_cfg.duration_ms / 1000u));
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols,
              s_pending_cfg.mode == NET_ARP_MODE_FORWARD ? "FORWARD: victim -> gateway"
                                                         : "POISON ONLY: traffic disrupted",
              AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "poison sent %lu  err %lu", (unsigned long)s_ctrl.poison_sent,
                   (unsigned long)s_ctrl.poison_errors);
    draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "RX %lu  fwd %lu  err %lu", (unsigned long)s_ctrl.rx_frames,
                   (unsigned long)s_ctrl.forwarded, (unsigned long)s_ctrl.forward_errors);
    draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    tenths_text(s_ctrl.elapsed_ms, el, sizeof el);
    tenths_text(s_ctrl.remaining_ms, rem, sizeof rem);
    (void)snprintf(line, sizeof line, "elapsed %ss  rem %ss", el, rem);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    if (s_ctrl.poison_errors > 0u || s_ctrl.forward_errors > 0u) {
        draw_line(s, x, y, cols, "TX failing: check errors", AKN_THEME_ERROR);
    }
    draw_line(s, x, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), cols, "BACK stops and restores",
              AKN_THEME_FG);
}

static void result_restore_text(char *out, size_t n)
{
    if (!s_ctrl.restore_attempted) {
        (void)snprintf(out, n, "restore: none");
    } else if (s_ctrl.restore_ok) {
        (void)snprintf(out, n, "restore: ok");
    } else {
        (void)snprintf(out, n, "restore: err (%lu)", (unsigned long)s_ctrl.restore_errors);
    }
}

static void result_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char restore[32];

    (void)snprintf(line, sizeof line, "MODE %s",
                   s_pending_cfg.mode == NET_ARP_MODE_FORWARD ? "FORWARD" : "POISON ONLY");
    draw_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "STOPPED: %s", net_arp_stop_reason_str(s_ctrl.stop_reason));
    draw_line(s, x, y, cols, line,
              s_ctrl.stop_reason == NET_ARP_STOP_ERROR ? AKN_THEME_ERROR : AKN_THEME_FG);
    y = (int16_t)(y + 12);
    result_restore_text(restore, sizeof restore);
    draw_line(s, x, y, cols, restore, s_ctrl.restore_ok ? AKN_THEME_ACTIVE : AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "poison sent %lu err %lu", (unsigned long)s_ctrl.poison_sent,
                   (unsigned long)s_ctrl.poison_errors);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "restore sent %lu err %lu",
                   (unsigned long)s_ctrl.restore_sent, (unsigned long)s_ctrl.restore_errors);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "RX %lu  fwd %lu  err %lu", (unsigned long)s_ctrl.rx_frames,
                   (unsigned long)s_ctrl.forwarded, (unsigned long)s_ctrl.forward_errors);
    draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    draw_line(s, x, (int16_t)(c.y + c.h - gfx_font_mono10.h - 2), cols, "OK/BACK: setup",
              AKN_THEME_FG);
}

/* ---- events ------------------------------------------------------------------------------ */

static void chan_choose(void)
{
    if (s_chan_sel >= s_chan_count) {
        return;
    }
    const chan_entry_t *e = &s_chan_entries[s_chan_sel];
    s_channel = e->channel;
    s_setup_row = 0u;
    s_mode = MODE_SETUP;
    AKN_LOGI("arpspoof", "channel %u source=%s", (unsigned)s_channel,
             e->manual ? "manual" : "survey");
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
    switch (s_setup_row) {
        case ROW_VICTIM_IP:
            editor_open(EDIT_VICTIM_IP);
            return;
        case ROW_VICTIM_MAC:
            editor_open(EDIT_VICTIM_MAC);
            return;
        case ROW_GATEWAY_IP:
            editor_open(EDIT_GATEWAY_IP);
            return;
        case ROW_GATEWAY_MAC:
            editor_open(EDIT_GATEWAY_MAC);
            return;
        case ROW_ATTACKER_MAC:
            editor_open(EDIT_ATTACKER_MAC);
            return;
        case ROW_MODE:
        case ROW_INTERVAL:
        case ROW_DURATION:
            if (row_adjust(s_setup_row, 1)) {
                invalidate_all();
                akn_buzzer_click();
            } else {
                akn_buzzer_reject();
            }
            return;
        case ROW_START:
            ask_start();
            return;
        case ROW_COUNT:
            return;
    }
}

static bool edit_event(const akn_event_t *e)
{
    const bool press_or_repeat = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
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

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        if (s_mode == MODE_RUNNING) {
            step_run();
            return true;
        }
        return false;
    }
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_DIAG_SAMPLE) {
        if (s_mode == MODE_CHANNEL) {
            chan_refresh();
            invalidate_all();
            return true;
        }
        return false;
    }
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    if (s_mode == MODE_EDIT) {
        return edit_event(e);
    }

    const bool press_or_repeat = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    const bool short_press = e->key.action == AKN_KEY_SHORT;
    const akn_key_t key = (akn_key_t)e->key.key;

    if (s_mode == MODE_RUNNING) {
        if (short_press && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            stop_user();
        }
        return true;
    }
    if (s_mode == MODE_RESULT) {
        if (short_press && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            s_mode = MODE_SETUP;
            invalidate_all();
        }
        return true;
    }
    if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
        if (!press_or_repeat) {
            return true;
        }
        int dir = key == AKN_KEY_DOWN ? 1 : -1;
        if (s_mode == MODE_CHANNEL && s_chan_count > 0u) {
            size_t next =
                (s_chan_sel + s_chan_count + (dir > 0 ? 1u : s_chan_count - 1u)) % s_chan_count;
            chan_select(next);
        } else if (s_mode == MODE_SETUP) {
            setup_move(dir);
        }
        return true;
    }
    if (key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) {
        if (!press_or_repeat) {
            return true;
        }
        int dir = key == AKN_KEY_RIGHT ? 1 : -1;
        if (s_mode == MODE_CHANNEL && s_chan_sel < s_chan_count &&
            s_chan_entries[s_chan_sel].manual) {
            if (dir > 0) {
                s_channel = (uint8_t)(s_channel % 14u + 1u);
            } else {
                s_channel = (uint8_t)((s_channel + 12u) % 14u + 1u);
            }
            s_chan_entries[s_chan_sel].channel = s_channel;
            AKN_LOGI("arpspoof", "channel %u source=manual", (unsigned)s_channel);
            invalidate_all();
            akn_buzzer_click();
        } else if (s_mode == MODE_SETUP) {
            if (row_adjust(s_setup_row, dir)) {
                invalidate_all();
                akn_buzzer_click();
            } else {
                akn_buzzer_reject();
            }
        } else {
            akn_buzzer_reject();
        }
        return true;
    }
    if (key == AKN_KEY_OK) {
        if (!short_press) {
            return true;
        }
        if (s_mode == MODE_WARN) {
            s_mode = MODE_CHANNEL;
            chan_refresh();
            invalidate_all();
            akn_buzzer_click();
        } else if (s_mode == MODE_CHANNEL) {
            chan_choose();
        } else if (s_mode == MODE_SETUP) {
            setup_activate();
        }
        return true;
    }
    if (key == AKN_KEY_BACK) {
        if (!short_press) {
            return true;
        }
        if (s_mode == MODE_SETUP) {
            s_mode = MODE_CHANNEL;
            invalidate_all();
            return true;
        }
        if (s_mode == MODE_CHANNEL) {
            s_mode = MODE_WARN;
            invalidate_all();
            return true;
        }
        return false; /* WARN: akn_ui pops the app */
    }
    return true;
}

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    switch (s_mode) {
        case MODE_WARN:
            warn_render(self, s);
            break;
        case MODE_CHANNEL:
            chan_render(self, s);
            break;
        case MODE_SETUP:
            setup_render(self, s);
            break;
        case MODE_EDIT:
            editor_render(s);
            break;
        case MODE_RUNNING:
            running_render(self, s);
            break;
        case MODE_RESULT:
            result_render(self, s);
            break;
    }
}

/* ---- app lifecycle ----------------------------------------------------------------------- */

static akn_err_t app_on_start(void **state)
{
    (void)state;
    memset(&s_survey, 0, sizeof s_survey);
    memset(s_chan_entries, 0, sizeof s_chan_entries);
    memset(&s_ctrl, 0, sizeof s_ctrl);
    memset(&s_pending_cfg, 0, sizeof s_pending_cfg);
    s_screen = (akn_screen_t){
        .name = "ARP Spoof",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    s_mode = MODE_WARN;
    s_running = false;
    s_chan_count = 0u;
    s_chan_sel = 0u;
    s_chan_top = 0u;
    s_channel = 6u;
    s_setup_row = 0u;
    s_mode_sel = 0u;
    s_interval_sel = INTERVAL_DEFAULT;
    s_duration_sel = DURATION_DEFAULT;
    s_edit_field = EDIT_NONE;
    s_tx_ok = 0u;
    s_tx_err = 0u;
    (void)snprintf(s_victim_ip, sizeof s_victim_ip, "192.168.1.100");
    (void)snprintf(s_victim_mac, sizeof s_victim_mac, "aa:bb:cc:dd:ee:01");
    (void)snprintf(s_gateway_ip, sizeof s_gateway_ip, "192.168.1.1");
    (void)snprintf(s_gateway_mac, sizeof s_gateway_mac, "00:11:22:33:44:55");
    (void)snprintf(s_attacker_mac, sizeof s_attacker_mac, "02:00:00:00:00:01");

    s_wifi_started = akn_wifi_start() == AKN_OK;
    chan_refresh();
    AKN_LOGI("arpspoof", "open ch=%u survey=%s", (unsigned)s_channel,
             s_wifi_started ? "on" : "off");
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    if (s_running) {
        (void)net_arp_ctrl_stop_user(&s_ctrl, akn_hal_now_us(), app_tx, NULL);
        refresh_tx_stats();
        AKN_LOGI("arpspoof", "exit restore=%lu restore_ok=%u poison=%lu",
                 (unsigned long)s_ctrl.restore_sent, s_ctrl.restore_ok ? 1u : 0u,
                 (unsigned long)s_ctrl.poison_sent);
        s_running = false;
    }
    arp_tick_stop();
    akn_net_attack_close();
    if (s_wifi_started) {
        akn_wifi_stop();
        s_wifi_started = false;
    }
    AKN_LOGI("arpspoof", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_net_attack = {
    .id = "arpspoof",
    .title = "Net: ARP Spoof",
    .category = "Network",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0, /* always available on the ESP32-S3 (ADR-0030) */
};
