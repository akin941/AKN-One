/*
 * app_wifi_evil_twin.c — Wi-Fi Evil Twin + Captive Portal (TASKS.md AKN-0008,
 * ADR-0059, SECURITY_SCOPE §3.1/§4/§8). Flow: pick an SSID from the survey
 * list or type one manually, choose channel, security (open or WPA2-PSK with a
 * password) and one of the two built-in portal templates, then an explicit
 * confirmation naming SSID/channel/security/template, stating that captures
 * are saved to storage and warning that the single radio cannot run the evil
 * twin AP and deauth/monitor together. Starting stops the survey radio first,
 * opens the softAP + HTTP portal + captive DNS through the port; the running
 * screen shows AP status, connected clients, capture count, portal address
 * and "BACK stops now". BACK stops AP/HTTP/DNS and the tick source
 * immediately; leaving the app stops everything in on_stop.
 *
 * Captured forms arrive on the HTTP task and only enter the lock-free bounded
 * store queue; the app worker writes them to captures/portal_NNNN.txt through
 * akn_storage. SSID, AP password and captured values are drawn on screen and
 * written to the user's storage only: console logs carry counts, state
 * labels, channel/security/template ids and error names.
 */
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_buzzer.h"
#include "akn_diag.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "akn_wifi.h"
#include "akn_wifi_ap_port.h"
#include "gfx_font.h"
#include "portal_core.h"
#include "portal_ctrl.h"
#include "portal_store.h"
#include "portal_tick.h"
#include "survey.h"
#include "ui_dialog.h"

#define SSID_MANUAL_DEFAULT "AKN-Setup"
#define PASS_DEFAULT        "aknportal1"
#define PORTAL_EDIT_ALPHABET \
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_.@!#$%*+"
#define PORTAL_EDIT_ALPHABET_LEN (sizeof(PORTAL_EDIT_ALPHABET) - 1u)
#define PORTAL_SSID_EDIT_MAX     PORTAL_AP_SSID_MAX
#define PORTAL_PASS_EDIT_MAX     PORTAL_AP_PASS_MAX

typedef enum {
    MODE_SETUP = 0,
    MODE_SSID_EDIT,
    MODE_PASS_EDIT,
    MODE_RUNNING,
    MODE_STOPPED,
} app_mode_t;

typedef enum {
    ROW_SSID = 0,
    ROW_CHANNEL,
    ROW_SECURITY,
    ROW_PASSWORD,
    ROW_TEMPLATE,
    ROW_START,
    ROW_COUNT
} setup_row_t;

typedef struct {
    uint8_t ssid[PORTAL_AP_SSID_MAX];
    uint8_t ssid_len;
    uint8_t channel;
} survey_ssid_t;

static akn_screen_t s_screen;
static app_mode_t s_mode;
static bool s_wifi_started;
static bool s_running;

/* Survey snapshot and filtered SSID list (PSRAM, linker.lf). */
static wifi_survey_t s_survey;
static survey_ssid_t s_ssids[WIFI_SURVEY_MAX_AP];
static size_t s_ssid_count;
static size_t s_ssid_sel; /* 0..count-1 = survey AP, count = manual */
static char s_manual_ssid[PORTAL_AP_SSID_MAX + 1u];
static uint8_t s_manual_len;

/* Setup state. */
static size_t s_setup_row;
static uint8_t s_channel;
static portal_security_t s_security;
static char s_password[PORTAL_AP_PASSWORD_MAX];
static uint8_t s_template_sel;
static portal_cfg_t s_pending_cfg;
static portal_ctrl_t s_ctrl;
static char s_val[40];

/* Text editor state (manual SSID or WPA2 password). */
static char s_edit_buf[PORTAL_AP_PASSWORD_MAX];
static uint8_t s_edit_len;
static uint8_t s_edit_cursor;
static uint8_t s_edit_max;

/* Store counter baseline captured when a run starts. */
static uint32_t s_base_received;
static uint32_t s_base_saved;
static uint32_t s_base_failed;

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

static void current_ssid(const uint8_t **ssid, uint8_t *len)
{
    if (s_ssid_sel < s_ssid_count) {
        *ssid = s_ssids[s_ssid_sel].ssid;
        *len = s_ssids[s_ssid_sel].ssid_len;
        return;
    }
    *ssid = (const uint8_t *)s_manual_ssid;
    *len = s_manual_len;
}

static void ssid_preview(char *out, size_t n, size_t max_chars)
{
    const uint8_t *ssid = NULL;
    uint8_t len = 0u;
    current_ssid(&ssid, &len);
    char full[PORTAL_AP_SSID_MAX + 1u];
    ssid_to_text(ssid, len, full, sizeof full);
    if (strlen(full) <= max_chars) {
        (void)snprintf(out, n, "%s", full);
    } else {
        (void)snprintf(out, n, "%.*s..", (int)max_chars, full);
    }
}

static void confirm_ssid_text(char *out, size_t n)
{
    const uint8_t *ssid = NULL;
    uint8_t len = 0u;
    current_ssid(&ssid, &len);
    char full[PORTAL_AP_SSID_MAX + 1u];
    ssid_to_text(ssid, len, full, sizeof full);
    if (len > 17u) {
        (void)snprintf(out, n, "%.17s...", full);
    } else {
        (void)snprintf(out, n, "%s", full);
    }
}

static const char *security_setup_label(void)
{
    return s_security == PORTAL_SEC_WPA2_PSK ? "WPA2" : "open";
}

static const char *template_name(void)
{
    return portal_template_name((portal_template_t)s_template_sel);
}

/* ---- survey list ------------------------------------------------------------------------- */

static void survey_refresh(void)
{
    bool manual = (s_ssid_sel >= s_ssid_count);
    size_t old_sel = s_ssid_sel;
    akn_wifi_survey_copy(&s_survey);
    size_t count = 0u;
    size_t n = survey_ap_count(&s_survey);
    for (size_t i = 0u; i < n && count < WIFI_SURVEY_MAX_AP; i++) {
        const wifi_ap_t *ap = survey_ap_at(&s_survey, i);
        if (ap == NULL || ap->hidden || ap->ssid_len == 0u ||
            ap->ssid_len > PORTAL_AP_SSID_MAX || ap->channel < PORTAL_CHANNEL_MIN ||
            ap->channel > PORTAL_CHANNEL_MAX) {
            continue;
        }
        survey_ssid_t *e = &s_ssids[count++];
        memcpy(e->ssid, ap->ssid, ap->ssid_len);
        e->ssid_len = ap->ssid_len;
        e->channel = ap->channel;
    }
    s_ssid_count = count;
    if (manual) {
        s_ssid_sel = count;
    } else if (old_sel < count) {
        s_ssid_sel = old_sel;
    } else {
        s_ssid_sel = count; /* previous AP vanished: fall back to manual */
    }
}

/* ---- text editor ------------------------------------------------------------------------- */

static int alphabet_index(char c)
{
    for (size_t i = 0u; i < PORTAL_EDIT_ALPHABET_LEN; i++) {
        if (PORTAL_EDIT_ALPHABET[i] == c) {
            return (int)i;
        }
    }
    return -1;
}

static void editor_open(app_mode_t mode)
{
    memset(s_edit_buf, 0, sizeof s_edit_buf);
    if (mode == MODE_SSID_EDIT) {
        const uint8_t *ssid = NULL;
        uint8_t len = 0u;
        current_ssid(&ssid, &len);
        memcpy(s_edit_buf, ssid, len);
        s_edit_len = len;
        s_edit_max = PORTAL_SSID_EDIT_MAX;
    } else {
        size_t len = strlen(s_password);
        if (len > PORTAL_PASS_EDIT_MAX) {
            len = PORTAL_PASS_EDIT_MAX;
        }
        memcpy(s_edit_buf, s_password, len);
        s_edit_len = (uint8_t)len;
        s_edit_max = PORTAL_PASS_EDIT_MAX;
    }
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = s_edit_len;
    s_mode = mode;
    invalidate_all();
}

static bool editor_adjust(int dir)
{
    if (s_edit_cursor < s_edit_len) {
        int idx = alphabet_index(s_edit_buf[s_edit_cursor]);
        size_t base = (idx < 0) ? 0u : (size_t)idx;
        size_t next = (dir > 0) ? (base + 1u) % PORTAL_EDIT_ALPHABET_LEN
                                : (base + PORTAL_EDIT_ALPHABET_LEN - 1u) %
                                      PORTAL_EDIT_ALPHABET_LEN;
        s_edit_buf[s_edit_cursor] = PORTAL_EDIT_ALPHABET[next];
        return true;
    }
    if (s_edit_len >= s_edit_max) {
        return false;
    }
    s_edit_buf[s_edit_len++] = PORTAL_EDIT_ALPHABET[0];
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
    s_edit_buf[s_edit_len++] = PORTAL_EDIT_ALPHABET[0];
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = (uint8_t)(s_edit_len - 1u);
    return true;
}

static void editor_finish(void)
{
    s_edit_buf[s_edit_len] = '\0';
    if (s_mode == MODE_SSID_EDIT) {
        if (s_edit_len == 0u) {
            akn_buzzer_reject();
            return;
        }
        memcpy(s_manual_ssid, s_edit_buf, s_edit_len);
        s_manual_ssid[s_edit_len] = '\0';
        s_manual_len = s_edit_len;
        s_ssid_sel = s_ssid_count; /* manual selection */
        AKN_LOGI("portal", "ssid manual len=%u", (unsigned)s_manual_len);
    } else {
        memcpy(s_password, s_edit_buf, s_edit_len);
        s_password[s_edit_len] = '\0';
        AKN_LOGI("portal", "password len=%u", (unsigned)s_edit_len);
    }
    s_mode = MODE_SETUP;
    invalidate_all();
    akn_buzzer_click();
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
        if (c < 0x20u || c > 0x7Eu) {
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

static void editor_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char disp[64];

    if (s_mode == MODE_SSID_EDIT) {
        (void)snprintf(line, sizeof line, "SSID (1-%u)", (unsigned)PORTAL_SSID_EDIT_MAX);
    } else {
        (void)snprintf(line, sizeof line, "WPA2 password (%u-%u)", (unsigned)PORTAL_AP_PASS_MIN,
                       (unsigned)PORTAL_AP_PASS_MAX);
    }
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_ACCENT, AKN_THEME_BG, true);
    y = (int16_t)(y + 14);
    editor_display(disp, sizeof disp);
    (void)snprintf(line, sizeof line, "%s", disp);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 16);
    (void)snprintf(line, sizeof line, "len %u/%u", (unsigned)s_edit_len, (unsigned)s_edit_max);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 16);
    (void)snprintf(line, sizeof line, "L/R move U/D char");
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "OK add/del");
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "BACK save");
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
}

/* ---- setup ------------------------------------------------------------------------------- */

static const char *setup_value(size_t row)
{
    switch (row) {
        case ROW_SSID:
            ssid_preview(s_val, sizeof s_val, 14u);
            return s_val;
        case ROW_CHANNEL:
            (void)snprintf(s_val, sizeof s_val, "ch %u", (unsigned)s_channel);
            return s_val;
        case ROW_SECURITY:
            return security_setup_label();
        case ROW_PASSWORD:
            if (s_security != PORTAL_SEC_WPA2_PSK) {
                return "-";
            }
            (void)snprintf(s_val, sizeof s_val, "set(%u)", (unsigned)strlen(s_password));
            return s_val;
        case ROW_TEMPLATE:
            return template_name();
        case ROW_START:
            return "OK";
        case ROW_COUNT:
            break;
    }
    return "";
}

static void draw_footer_lines(gfx_surface_t *s, gfx_rect_t c)
{
    int16_t y2 = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    int16_t y1 = (int16_t)(y2 - 12);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y1, "single radio: AP only",
                   AKN_THEME_FG, AKN_THEME_BG, true);
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, y2, "captures saved to storage",
                   AKN_THEME_FG, AKN_THEME_BG, true);
}

static void setup_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    static const char *const k_labels[ROW_COUNT] = {"SSID",     "Channel", "Security",
                                                    "Password", "Template", "Start portal"};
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
    draw_footer_lines(s, c);
}

static bool row_adjust(size_t row, int dir)
{
    switch (row) {
        case ROW_SSID: {
            size_t n = s_ssid_count + 1u;
            size_t next = (dir > 0) ? (s_ssid_sel + 1u) % n
                                    : (s_ssid_sel + n - 1u) % n;
            s_ssid_sel = next;
            if (next < s_ssid_count) {
                uint8_t ch = s_ssids[next].channel;
                if (ch >= PORTAL_CHANNEL_MIN && ch <= PORTAL_CHANNEL_MAX) {
                    s_channel = ch;
                }
                AKN_LOGI("portal", "ssid ap ch=%u", (unsigned)s_channel);
            } else {
                AKN_LOGI("portal", "ssid manual");
            }
            return true;
        }
        case ROW_CHANNEL:
            if (dir > 0) {
                s_channel = (s_channel >= PORTAL_CHANNEL_MAX) ? PORTAL_CHANNEL_MIN
                                                              : (uint8_t)(s_channel + 1u);
            } else {
                s_channel = (s_channel <= PORTAL_CHANNEL_MIN) ? PORTAL_CHANNEL_MAX
                                                              : (uint8_t)(s_channel - 1u);
            }
            AKN_LOGI("portal", "channel %u", (unsigned)s_channel);
            return true;
        case ROW_SECURITY:
            s_security = (s_security == PORTAL_SEC_OPEN) ? PORTAL_SEC_WPA2_PSK
                                                         : PORTAL_SEC_OPEN;
            AKN_LOGI("portal", "security %s", portal_security_str(s_security));
            return true;
        case ROW_PASSWORD:
            return false;
        case ROW_TEMPLATE:
            s_template_sel =
                (uint8_t)((dir > 0) ? ((size_t)s_template_sel + 1u) % PORTAL_TEMPLATE_COUNT
                                    : ((size_t)s_template_sel + PORTAL_TEMPLATE_COUNT - 1u) %
                                          PORTAL_TEMPLATE_COUNT);
            AKN_LOGI("portal", "template %s",
                     portal_template_slug((portal_template_t)s_template_sel));
            return true;
        case ROW_START:
        case ROW_COUNT:
            return false;
    }
    return false;
}

static void build_cfg(portal_cfg_t *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    const uint8_t *ssid = NULL;
    uint8_t len = 0u;
    current_ssid(&ssid, &len);
    if (len > PORTAL_AP_SSID_MAX) {
        len = PORTAL_AP_SSID_MAX;
    }
    memcpy(cfg->ssid, ssid, len);
    cfg->ssid_len = len;
    cfg->channel = s_channel;
    cfg->security = s_security;
    cfg->template_id = s_template_sel;
    if (s_security == PORTAL_SEC_WPA2_PSK) {
        size_t plen = strlen(s_password);
        if (plen >= PORTAL_AP_PASSWORD_MAX) {
            plen = PORTAL_AP_PASSWORD_MAX - 1u;
        }
        memcpy(cfg->password, s_password, plen);
        cfg->password[plen] = '\0';
    }
}

/* ---- run control ------------------------------------------------------------------------- */

static void run_counts(uint32_t *captures, uint32_t *saved, uint32_t *failed, akn_err_t *err)
{
    portal_store_stats_t st;
    portal_store_stats(&st);
    *captures = st.received - s_base_received;
    *saved = st.saved - s_base_saved;
    *failed = st.failed - s_base_failed;
    if (err != NULL) {
        *err = st.last_err;
    }
}

static void app_capture_cb(void *ctx, const portal_capture_t *capture)
{
    (void)ctx;
    (void)portal_store_enqueue(capture);
}

static void finish_run(portal_stop_reason_t reason)
{
    if (!s_running) {
        return;
    }
    (void)portal_ctrl_stop(&s_ctrl, akn_hal_now_us(), reason);
    portal_tick_stop();
    akn_wifi_ap_close();
    s_running = false;
    s_mode = MODE_STOPPED;
    if (portal_store_has_pending() && !portal_store_worker_active()) {
        (void)akn_app_worker_start(portal_store_worker, NULL);
    }
    uint32_t caps = 0u;
    uint32_t saved = 0u;
    uint32_t failed = 0u;
    run_counts(&caps, &saved, &failed, NULL);
    AKN_LOGI("portal", "stop reason=%s captures=%lu saved=%lu failed=%lu",
             portal_stop_reason_str(s_ctrl.stop_reason), (unsigned long)caps,
             (unsigned long)saved, (unsigned long)failed);
    invalidate_all();
}

static void stop_user(void)
{
    finish_run(PORTAL_STOP_USER);
}

static void start_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("portal", "start cancelled");
        return;
    }
    if (s_wifi_started) {
        akn_wifi_stop(); /* single radio: the survey listener yields to the AP */
        s_wifi_started = false;
    }
    portal_store_stats_t st;
    portal_store_stats(&st);
    s_base_received = st.received;
    s_base_saved = st.saved;
    s_base_failed = st.failed;

    portal_ctrl_init(&s_ctrl);
    akn_err_t err = portal_ctrl_confirm(&s_ctrl, &s_pending_cfg);
    if (err != AKN_OK) {
        AKN_LOGW("portal", "confirm refused: %s", akn_err_str(err));
        alert("Invalid setup", "Check SSID and WPA2 password.");
        return;
    }
    err = portal_ctrl_start(&s_ctrl, akn_hal_now_us());
    if (err != AKN_OK) {
        AKN_LOGW("portal", "start failed: %s", akn_err_str(err));
        alert("Invalid setup", "The portal could not start.");
        return;
    }
    err = akn_wifi_ap_open(&s_pending_cfg, app_capture_cb, NULL);
    if (err != AKN_OK) {
        (void)portal_ctrl_stop(&s_ctrl, akn_hal_now_us(), PORTAL_STOP_ERROR);
        AKN_LOGW("portal", "ap open failed: %s", akn_err_str(err));
        alert("AP error", "The access point could not start.");
        return;
    }
    err = portal_ctrl_ap_up(&s_ctrl, akn_hal_now_us());
    if (err != AKN_OK) {
        (void)portal_ctrl_stop(&s_ctrl, akn_hal_now_us(), PORTAL_STOP_ERROR);
        akn_wifi_ap_close();
        AKN_LOGW("portal", "ap up failed: %s", akn_err_str(err));
        alert("AP error", "The access point could not start.");
        return;
    }
    err = portal_tick_start();
    if (err != AKN_OK) {
        (void)portal_ctrl_stop(&s_ctrl, akn_hal_now_us(), PORTAL_STOP_ERROR);
        akn_wifi_ap_close();
        AKN_LOGW("portal", "timer failed: %s", akn_err_str(err));
        alert("Timer error", "The portal timer could not start.");
        return;
    }
    s_running = true;
    s_mode = MODE_RUNNING;
    AKN_LOGI("portal", "start ch=%u sec=%s tpl=%s", (unsigned)s_pending_cfg.channel,
             portal_security_str(s_pending_cfg.security),
             portal_template_slug((portal_template_t)s_pending_cfg.template_id));
    invalidate_all();
}

static void ask_start(void)
{
    portal_cfg_t cfg;
    build_cfg(&cfg);
    portal_ctrl_t tmp;
    portal_ctrl_init(&tmp);
    akn_err_t err = portal_ctrl_confirm(&tmp, &cfg);
    if (err != AKN_OK) {
        AKN_LOGW("portal", "confirm refused: %s", akn_err_str(err));
        alert("Invalid setup", "WPA2 needs an 8-63 char password.");
        return;
    }
    s_pending_cfg = cfg;

    char ssid_show[28];
    confirm_ssid_text(ssid_show, sizeof ssid_show);
    char msg[160];
    (void)snprintf(msg, sizeof msg,
                   "SSID %s\nch=%u %s %s\ncaptures are saved to storage\n"
                   "same radio cannot run evil twin AP and deauth/monitor together",
                   ssid_show, (unsigned)cfg.channel, security_setup_label(), template_name());
    AKN_LOGI("portal", "confirm ch=%u sec=%s tpl=%s", (unsigned)cfg.channel,
             portal_security_str(cfg.security),
             portal_template_slug((portal_template_t)cfg.template_id));
    (void)akn_ui_dialog_confirm("Start evil twin?", msg, start_confirmed, NULL);
}

static void step_portal(void)
{
    uint16_t clients = 0u;
    (void)akn_wifi_ap_client_count(&clients);
    (void)portal_ctrl_update(&s_ctrl, akn_hal_now_us(), clients);
    uint32_t caps = 0u;
    uint32_t saved = 0u;
    uint32_t failed = 0u;
    run_counts(&caps, &saved, &failed, NULL);
    while (s_ctrl.captures < caps && portal_ctrl_add_capture(&s_ctrl)) {
    }
    if (portal_store_has_pending() && !portal_store_worker_active()) {
        (void)akn_app_worker_start(portal_store_worker, NULL);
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
    if (s_setup_row == ROW_SSID) {
        editor_open(MODE_SSID_EDIT);
        akn_buzzer_click();
        return;
    }
    if (s_setup_row == ROW_PASSWORD) {
        if (s_security != PORTAL_SEC_WPA2_PSK) {
            akn_buzzer_reject();
            return;
        }
        editor_open(MODE_PASS_EDIT);
        akn_buzzer_click();
        return;
    }
    if (row_adjust(s_setup_row, 1)) {
        invalidate_all();
        akn_buzzer_click();
    } else {
        akn_buzzer_reject();
    }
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

static void running_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char ssid[PORTAL_AP_SSID_MAX + 1u];
    uint32_t caps = 0u;
    uint32_t saved = 0u;
    uint32_t failed = 0u;
    akn_err_t err = AKN_OK;
    run_counts(&caps, &saved, &failed, &err);

    (void)snprintf(line, sizeof line, "AP UP ch=%u %s", (unsigned)s_pending_cfg.channel,
                   portal_security_str(s_pending_cfg.security));
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    ssid_to_text(s_pending_cfg.ssid, s_pending_cfg.ssid_len, ssid, sizeof ssid);
    (void)snprintf(line, sizeof line, "SSID %s", ssid);
    draw_run_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_run_line(s, x, y, cols, "portal " AKN_WIFI_AP_PORTAL_IP, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "clients %u", (unsigned)s_ctrl.client_count);
    draw_run_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "captures %lu saved %lu", (unsigned long)caps,
                   (unsigned long)saved);
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    if (failed > 0u) {
        (void)snprintf(line, sizeof line, "save err: %s", akn_err_str(err));
        draw_run_line(s, x, y, cols, line, AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
    }
    draw_run_line(s, x, y, cols, "BACK stops now", AKN_THEME_FG);
    draw_footer_lines(s, c);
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
    char ssid[PORTAL_AP_SSID_MAX + 1u];
    uint32_t caps = 0u;
    uint32_t saved = 0u;
    uint32_t failed = 0u;
    akn_err_t err = AKN_OK;
    run_counts(&caps, &saved, &failed, &err);

    draw_run_line(s, x, y, cols, "AP down", AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "STOPPED: %s",
                   portal_stop_reason_str(s_ctrl.stop_reason));
    draw_run_line(s, x, y, cols, line,
                  s_ctrl.stop_reason == PORTAL_STOP_ERROR ? AKN_THEME_ERROR : AKN_THEME_FG);
    y = (int16_t)(y + 12);
    ssid_to_text(s_pending_cfg.ssid, s_pending_cfg.ssid_len, ssid, sizeof ssid);
    (void)snprintf(line, sizeof line, "SSID %s ch=%u", ssid,
                   (unsigned)s_pending_cfg.channel);
    draw_run_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "captures %lu saved %lu", (unsigned long)caps,
                   (unsigned long)saved);
    draw_run_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    if (failed > 0u) {
        (void)snprintf(line, sizeof line, "failed %lu: %s", (unsigned long)failed,
                       akn_err_str(err));
        draw_run_line(s, x, y, cols, line, AKN_THEME_ERROR);
    } else {
        draw_run_line(s, x, y, cols, "AP+HTTP+DNS off", AKN_THEME_FG);
    }
    y = (int16_t)(y + 12);
    draw_run_line(s, x, y, cols, "OK/BACK: setup", AKN_THEME_FG);
    draw_footer_lines(s, c);
}

/* ---- events ------------------------------------------------------------------------------ */

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        if (s_mode == MODE_RUNNING) {
            step_portal();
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
            stop_user();
        }
        return true; /* every key is the run's while the AP serves */
    }
    if (s_mode == MODE_STOPPED) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_BACK || key == AKN_KEY_OK)) {
            s_mode = MODE_SETUP;
            invalidate_all();
        }
        return true;
    }
    if (s_mode == MODE_SSID_EDIT || s_mode == MODE_PASS_EDIT) {
        if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
            if (!press_or_repeat) {
                return true;
            }
            if (editor_adjust(key == AKN_KEY_DOWN ? 1 : -1)) {
                invalidate_all();
                akn_buzzer_click();
            } else {
                akn_buzzer_reject();
            }
            return true;
        }
        if (key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) {
            if (!press_or_repeat) {
                return true;
            }
            if (key == AKN_KEY_LEFT && s_edit_cursor > 0u) {
                s_edit_cursor--;
                invalidate_all();
                akn_buzzer_click();
            } else if (key == AKN_KEY_RIGHT && s_edit_cursor < s_edit_len) {
                s_edit_cursor++;
                invalidate_all();
                akn_buzzer_click();
            } else {
                akn_buzzer_reject();
            }
            return true;
        }
        if (key == AKN_KEY_OK) {
            if (e->key.action == AKN_KEY_SHORT) {
                if (editor_ok()) {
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
                editor_finish();
            }
            return true;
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
        case MODE_SSID_EDIT:
        case MODE_PASS_EDIT:
            editor_render(self, s);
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
    memset(s_ssids, 0, sizeof s_ssids);
    memset(&s_ctrl, 0, sizeof s_ctrl);
    memset(&s_pending_cfg, 0, sizeof s_pending_cfg);
    memset(s_edit_buf, 0, sizeof s_edit_buf);
    portal_store_reset();
    s_screen = (akn_screen_t){
        .name = "WiFi Evil Twin",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    s_mode = MODE_SETUP;
    s_running = false;
    s_setup_row = ROW_SSID;
    s_ssid_count = 0u;
    s_ssid_sel = 0u;
    (void)snprintf(s_manual_ssid, sizeof s_manual_ssid, "%s", SSID_MANUAL_DEFAULT);
    s_manual_len = (uint8_t)strlen(s_manual_ssid);
    s_channel = 6u;
    s_security = PORTAL_SEC_OPEN;
    (void)snprintf(s_password, sizeof s_password, "%s", PASS_DEFAULT);
    s_template_sel = (uint8_t)PORTAL_TEMPLATE_WIFI_LOGIN;
    s_edit_len = 0u;
    s_edit_cursor = 0u;
    s_edit_max = 0u;
    s_base_received = 0u;
    s_base_saved = 0u;
    s_base_failed = 0u;

    akn_diag_log_memory("eviltwin-open");
    s_wifi_started = akn_wifi_start() == AKN_OK;
    survey_refresh();
    if (s_ssid_count > 0u) {
        s_ssid_sel = 0u;
        uint8_t ch = s_ssids[0].channel;
        if (ch >= PORTAL_CHANNEL_MIN && ch <= PORTAL_CHANNEL_MAX) {
            s_channel = ch;
        }
    } else {
        s_ssid_sel = s_ssid_count; /* manual */
    }
    AKN_LOGI("portal", "open aps=%u wifi=%s", (unsigned)s_ssid_count,
             s_wifi_started ? "scan" : "off");
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    if (s_running) {
        (void)portal_ctrl_stop_user(&s_ctrl, akn_hal_now_us());
        portal_tick_stop();
        akn_wifi_ap_close();
        s_running = false;
        uint32_t caps = 0u;
        uint32_t saved = 0u;
        uint32_t failed = 0u;
        run_counts(&caps, &saved, &failed, NULL);
        AKN_LOGI("portal", "stop reason=%s captures=%lu saved=%lu failed=%lu",
                 portal_stop_reason_str(s_ctrl.stop_reason), (unsigned long)caps,
                 (unsigned long)saved, (unsigned long)failed);
    }
    portal_tick_stop();
    akn_wifi_ap_close();
    if (s_wifi_started) {
        akn_wifi_stop();
        s_wifi_started = false;
    }
    akn_diag_log_memory("eviltwin-close");
    AKN_LOGI("portal", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_wifi_evil_twin = {
    .id = "eviltwin",
    .title = "WiFi: Evil Twin",
    .category = "WiFi",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0, /* always available on the ESP32-S3 (ADR-0030) */
};
