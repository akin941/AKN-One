/*
 * app_wps.c — WiFi: WPS PIN (TASKS.md AKN-0034, ADR-0082; engine/port
 * AKN-0028/ADR-0081, PIN core AKN-0027/ADR-0075). Operator-facing flow over
 * akn_wps_air_port:
 *   warning (authorised lab only, 3 wrong PINs can lock WPS, PIN/PSK are not
 *   logged) -> target list of survey APs advertising a WPS vendor IE, or
 *   manual BSSID/channel entry when the survey has none ("run Survey first")
 *   -> mode: Split PIN scan (10,000 + 1,000) or Single PIN (8 digits, WPS
 *   checksum validated) -> explicit confirmation naming target and bounds ->
 *   running screen (stage auth/assoc/EAPOL/M1-M8, attempts, split progress
 *   n/10000 and m/1000, failures/lockouts/countdown, masked PIN, BACK stops)
 *   -> result (DONE with PIN/SSID/PSK; LOCKED; NACK; TIMEOUT; EXHAUSTED;
 *   STOPPED; ERROR) -> Save (explicit confirmation) to
 *   captures/wps_result_NNNN.txt with read-back validation.
 *
 * Logs carry numbers, mode/state/result labels and error names only: never a
 * PIN, PSK, SSID, BSSID or key material. The first half of a split PIN is
 * shown only masked after HALF_FOUND. The port owns the radio and closes it
 * on every terminal state and stop; BACK from running stops immediately.
 */
#include <stdarg.h>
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
#include "akn_storage.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "akn_wifi.h"
#include "akn_wps_air_port.h"
#include "gfx_font.h"
#include "survey.h"
#include "ui_dialog.h"
#include "wps_pin.h"
#include "wps_store.h"
#include "wps_tick.h"

#define TARGET_VISIBLE_ROWS 10u
#define TARGET_ROW_STEP     14
#define EDIT_BSSID_MAX      17u
#define EDIT_PIN_MAX        WPS_PIN_LEN
#define ALPHA_BSSID         "0123456789abcdef:"
#define ALPHA_PIN           "0123456789"
#define RESULT_LINE_MAX     12u

typedef enum {
    MODE_WARN = 0,
    MODE_TARGET,
    MODE_MANUAL,
    MODE_BSSID_EDIT,
    MODE_MODE,
    MODE_PIN_EDIT,
    MODE_RUNNING,
    MODE_RESULT,
    MODE_SAVED,
} app_mode_t;

typedef enum {
    WPS_MODE_SPLIT = 0,
    WPS_MODE_SINGLE = 1,
} wps_mode_t;

typedef enum {
    RES_NONE = 0,
    RES_DONE,
    RES_LOCKED,
    RES_NACK,
    RES_TIMEOUT,
    RES_EXHAUSTED,
    RES_STOPPED,
    RES_ERROR,
} result_kind_t;

typedef enum {
    EDIT_NONE = 0,
    EDIT_BSSID,
    EDIT_PIN,
} edit_target_t;

typedef struct {
    uint8_t bssid[6];
    uint8_t ssid[32];
    uint8_t ssid_len;
    uint8_t channel;
    bool manual;
} wps_target_t;

typedef struct {
    char text[80];
    uint16_t fg;
} res_line_t;

static akn_screen_t s_screen;
static app_mode_t s_mode;
static bool s_wifi_started;

/* Survey snapshot and WPS-filtered target list (PSRAM, linker.lf). */
static EXT_RAM_BSS_ATTR wifi_survey_t s_survey;
static EXT_RAM_BSS_ATTR wps_target_t s_targets[WIFI_SURVEY_MAX_AP];
static size_t s_target_count;
static size_t s_target_sel;
static size_t s_target_top;
static wps_target_t s_target;

/* Manual target and editors. */
static uint8_t s_manual_bssid[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static uint8_t s_manual_channel = 6u;
static size_t s_manual_row;
static char s_edit_buf[40];
static uint8_t s_edit_len;
static uint8_t s_edit_cursor;
static uint8_t s_edit_max;
static edit_target_t s_edit_target;
static app_mode_t s_edit_origin;
static bool s_edit_err;

/* Mode selection and single PIN input (never logged). */
static wps_mode_t s_wps_mode;
static size_t s_mode_row;
static char s_pin[WPS_PIN_LEN + 1u];
static bool s_pin_set;

/* Running state. */
static wps_mode_t s_run_mode;
static wps_target_t s_run_target;
static bool s_port_open;
static akn_wps_air_port_status_t s_status;

/* Result and save state. */
static result_kind_t s_result;
static bool s_result_ap_locked;
static uint32_t s_result_attempts;
static uint32_t s_result_retry_ms;
static char s_res_pin[9];
static char s_res_ssid[33];
static char s_res_psk[65];
static uint16_t s_res_auth;
static uint16_t s_res_encr;
static char s_saved_path[WPS_STORE_PATH_MAX + 1u];

static void alert(const char *title, const char *text)
{
    (void)akn_ui_dialog_alert(title, text, NULL, NULL);
}

static void alert_error(const char *title, const char *what, akn_err_t err)
{
    char msg[96];
    (void)snprintf(msg, sizeof msg, "%s: %s", what, akn_err_str(err));
    (void)akn_ui_dialog_alert(title, msg, NULL, NULL);
}

static void invalidate_all(void)
{
    akn_ui_invalidate(&s_screen, akn_ui_content_rect());
}

static void fit_ascii(char *text, int16_t cols)
{
    if (cols < 0) {
        return;
    }
    size_t len = strlen(text);
    if (len <= (size_t)cols) {
        return;
    }
    text[cols] = '\0';
}

static void wipe_result(void)
{
    memset(s_res_pin, 0, sizeof s_res_pin);
    memset(s_res_ssid, 0, sizeof s_res_ssid);
    memset(s_res_psk, 0, sizeof s_res_psk);
    s_res_auth = 0u;
    s_res_encr = 0u;
    s_result = RES_NONE;
    s_result_ap_locked = false;
    s_result_attempts = 0u;
    s_result_retry_ms = 0u;
}

static void wipe_pin(void)
{
    memset(s_pin, 0, sizeof s_pin);
    s_pin_set = false;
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

static int hex_nibble(char c)
{
    if (c >= '0' && c <= '9') {
        return c - '0';
    }
    if (c >= 'a' && c <= 'f') {
        return c - 'a' + 10;
    }
    if (c >= 'A' && c <= 'F') {
        return c - 'A' + 10;
    }
    return -1;
}

static bool parse_mac(const char *s, uint8_t out[6])
{
    if (s == NULL || strlen(s) != 17u) {
        return false;
    }
    for (size_t i = 0u; i < 17u; i++) {
        if ((i % 3u) == 2u) {
            if (s[i] != ':') {
                return false;
            }
        } else if (hex_nibble(s[i]) < 0) {
            return false;
        }
    }
    for (size_t i = 0u; i < 6u; i++) {
        int hi = hex_nibble(s[i * 3u]);
        int lo = hex_nibble(s[i * 3u + 1u]);
        out[i] = (uint8_t)((hi << 4) | lo);
    }
    return true;
}

static void survey_refresh(void)
{
    size_t old_sel = s_target_sel;
    akn_wifi_survey_copy(&s_survey);
    size_t count = 0u;
    size_t n = survey_ap_count(&s_survey);
    for (size_t i = 0u; i < n && count < WIFI_SURVEY_MAX_AP; i++) {
        const wifi_ap_t *ap = survey_ap_at(&s_survey, i);
        if (ap == NULL || !ap->sec_valid || !ap->sec.wps_present || ap->channel < 1u ||
            ap->channel > 14u) {
            continue;
        }
        wps_target_t *t = &s_targets[count++];
        memset(t, 0, sizeof(*t));
        memcpy(t->bssid, ap->bssid, 6u);
        uint8_t slen = ap->ssid_len > 32u ? 32u : ap->ssid_len;
        memcpy(t->ssid, ap->ssid, slen);
        t->ssid_len = slen;
        t->channel = ap->channel;
        t->manual = false;
    }
    s_target_count = count;
    size_t total = count + 1u;
    if (old_sel < total) {
        s_target_sel = old_sel;
    } else {
        s_target_sel = 0u;
    }
    if (s_target_sel < s_target_top) {
        s_target_top = s_target_sel;
    } else if (s_target_sel >= s_target_top + TARGET_VISIBLE_ROWS) {
        s_target_top = s_target_sel - TARGET_VISIBLE_ROWS + 1u;
    }
    if (s_target_top > total - 1u) {
        s_target_top = 0u;
    }
}

/* ---- warning / target / manual / mode ---------------------------------------------------- */

static void draw_line(gfx_surface_t *s, int16_t x, int16_t y, int16_t cols, const char *text,
                      uint16_t fg)
{
    char line[112];
    (void)snprintf(line, sizeof line, "%s", text);
    fit_ascii(line, cols);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, fg, AKN_THEME_BG, true);
}

static void render_warn(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    draw_line(s, x, y, cols, "WPS PIN test", AKN_THEME_ACCENT);
    y = (int16_t)(y + 14);
    draw_line(s, x, y, cols, "authorised lab only", AKN_THEME_ACTIVE);
    y = (int16_t)(y + 14);
    draw_line(s, x, y, cols, "3 wrong PINs can lock WPS", AKN_THEME_ERROR);
    y = (int16_t)(y + 14);
    draw_line(s, x, y, cols, "owned AP only; 5 s/attempt", AKN_THEME_FG);
    y = (int16_t)(y + 14);
    draw_line(s, x, y, cols, "PIN/PSK are not logged", AKN_THEME_FG);
    y = (int16_t)(y + 14);
    draw_line(s, x, y, cols, "split or single PIN mode", AKN_THEME_FG);
    y = (int16_t)(y + 20);
    draw_line(s, x, y, cols, "OK: continue  BACK: exit", AKN_THEME_ACCENT);
}

static void target_row_text(size_t row, char *out, size_t n)
{
    if (row >= s_target_count) {
        (void)snprintf(out, n, "Manual BSSID/channel");
        return;
    }
    const wps_target_t *t = &s_targets[row];
    char ssid[WIFI_AP_SSID_MAX + 1u];
    if (t->ssid_len == 0u) {
        (void)snprintf(ssid, sizeof ssid, "(hidden)");
    } else {
        ssid_to_text(t->ssid, t->ssid_len, ssid, sizeof ssid);
    }
    (void)snprintf(out, n, "%s  ch%u", ssid, (unsigned)t->channel);
}

static void render_target(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    char line[112];
    int16_t y = (int16_t)(c.y + 4);
    (void)snprintf(line, sizeof line, "WPS targets %u+manual", (unsigned)s_target_count);
    draw_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    int16_t list_y = (int16_t)(y + 14);
    if (s_target_count == 0u) {
        draw_line(s, x, (int16_t)(y + 14), cols, "No WPS APs - run Survey first",
                  AKN_THEME_ERROR);
        list_y = (int16_t)(list_y + 14);
    }
    size_t total = s_target_count + 1u;
    for (size_t i = 0u; i < TARGET_VISIBLE_ROWS; i++) {
        size_t idx = s_target_top + i;
        if (idx >= total) {
            break;
        }
        bool selected = idx == s_target_sel;
        int16_t ry = (int16_t)(list_y + (int16_t)i * TARGET_ROW_STEP);
        if (selected) {
            gfx_fill(s, (gfx_rect_t){0, (int16_t)(ry - 1), c.w, TARGET_ROW_STEP},
                     AKN_THEME_SEL_BG);
        }
        char row[96];
        target_row_text(idx, row, sizeof row);
        fit_ascii(row, cols);
        (void)gfx_text(s, &gfx_font_mono10, x, ry, row,
                       selected ? AKN_THEME_SEL_FG : AKN_THEME_FG,
                       selected ? AKN_THEME_SEL_BG : AKN_THEME_BG, true);
    }
    int16_t fy = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    draw_line(s, x, (int16_t)(fy - 12), cols, "UP/DOWN select  OK open", AKN_THEME_FG);
    draw_line(s, x, fy, cols, "Survey WPS IE or manual", AKN_THEME_FG);
}

static void setup_row_draw(gfx_surface_t *s, gfx_rect_t c, size_t row, const char *label,
                           const char *value, bool selected)
{
    uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
    uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
    int16_t y = (int16_t)(AKN_THEME_STATUSBAR_H + (int16_t)row * AKN_THEME_ROW_H);
    if (selected) {
        gfx_fill(s, (gfx_rect_t){0, y, c.w, AKN_THEME_ROW_H}, bg);
    }
    int16_t ty = (int16_t)(y + AKN_THEME_ROW_TEXT_Y);
    (void)gfx_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, ty, label, fg, bg, true);
    int16_t vx = (int16_t)(c.w - AKN_THEME_TEXT_X - gfx_text_width(&gfx_font_mono16, value));
    (void)gfx_text(s, &gfx_font_mono16, vx, ty, value, fg, bg, true);
}

static void setup_footer(gfx_surface_t *s, gfx_rect_t c, const char *l1, const char *l2)
{
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t fy = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    draw_line(s, x, (int16_t)(fy - 12), cols, l1, AKN_THEME_FG);
    draw_line(s, x, fy, cols, l2, AKN_THEME_FG);
}

static const char *mode_label(wps_mode_t m)
{
    return m == WPS_MODE_SINGLE ? "Single PIN" : "Split PIN scan";
}

static void render_manual(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    char bssid[20];
    mac_text(s_manual_bssid, bssid, sizeof bssid);
    char ch[12];
    (void)snprintf(ch, sizeof ch, "ch %u", (unsigned)s_manual_channel);
    setup_row_draw(s, c, 0u, "BSSID", bssid, s_manual_row == 0u);
    setup_row_draw(s, c, 1u, "Channel", ch, s_manual_row == 1u);
    setup_row_draw(s, c, 2u, "Continue", "OK", s_manual_row == 2u);
    setup_footer(s, c, "Manual target: WPS unknown", "OK edit/select  BACK back");
}

static void render_mode(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    const char *pin_val = "-";
    if (s_wps_mode == WPS_MODE_SINGLE) {
        pin_val = s_pin_set ? "********" : "not set";
    }
    setup_row_draw(s, c, 0u, "Mode", mode_label(s_wps_mode), s_mode_row == 0u);
    setup_row_draw(s, c, 1u, "PIN", pin_val, s_mode_row == 1u);
    setup_row_draw(s, c, 2u, "Start", "OK", s_mode_row == 2u);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(AKN_THEME_STATUSBAR_H + 3 * AKN_THEME_ROW_H + 8);
    if (s_wps_mode == WPS_MODE_SINGLE) {
        draw_line(s, x, y, cols, "Single: one 8-digit PIN", AKN_THEME_FG);
    } else {
        draw_line(s, x, y, cols, "Split: 10000 + 1000 tries", AKN_THEME_FG);
    }
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "3 fails -> 30 s backoff", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "max 3 lockouts; AP lock locks", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "owned AP only; 5 s/attempt", AKN_THEME_FG);
    setup_footer(s, c, "OK edit/toggle  BACK back", "PIN/PSK not logged");
}

/* ---- editors ----------------------------------------------------------------------------- */

static const char *edit_alphabet(edit_target_t t)
{
    return t == EDIT_PIN ? ALPHA_PIN : ALPHA_BSSID;
}

static int alphabet_index(const char *alphabet, char c)
{
    for (size_t i = 0u; alphabet[i] != '\0'; i++) {
        if (alphabet[i] == c) {
            return (int)i;
        }
    }
    return -1;
}

static void editor_open(edit_target_t target)
{
    memset(s_edit_buf, 0, sizeof s_edit_buf);
    s_edit_err = false;
    s_edit_target = target;
    s_edit_origin = s_mode;
    if (target == EDIT_BSSID) {
        char bssid[20];
        mac_text(s_manual_bssid, bssid, sizeof bssid);
        size_t len = strlen(bssid);
        memcpy(s_edit_buf, bssid, len);
        s_edit_len = (uint8_t)len;
        s_edit_max = (uint8_t)EDIT_BSSID_MAX;
        s_mode = MODE_BSSID_EDIT;
    } else {
        if (s_pin_set) {
            memcpy(s_edit_buf, s_pin, WPS_PIN_LEN);
            s_edit_len = (uint8_t)WPS_PIN_LEN;
        } else {
            s_edit_len = 0u;
        }
        s_edit_max = (uint8_t)EDIT_PIN_MAX;
        s_mode = MODE_PIN_EDIT;
    }
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = s_edit_len;
    invalidate_all();
    akn_buzzer_click();
}

static bool editor_adjust(int dir)
{
    const char *alphabet = edit_alphabet(s_edit_target);
    size_t n = strlen(alphabet);
    if (s_edit_cursor < s_edit_len) {
        int idx = alphabet_index(alphabet, s_edit_buf[s_edit_cursor]);
        size_t base = (idx < 0) ? 0u : (size_t)idx;
        size_t next = (dir > 0) ? (base + 1u) % n : (base + n - 1u) % n;
        s_edit_buf[s_edit_cursor] = alphabet[next];
        s_edit_err = false;
        return true;
    }
    if (s_edit_len >= s_edit_max) {
        return false;
    }
    s_edit_buf[s_edit_len++] = alphabet[0];
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = (uint8_t)(s_edit_len - 1u);
    s_edit_err = false;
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
        s_edit_err = false;
        return true;
    }
    if (s_edit_len >= s_edit_max) {
        return false;
    }
    const char *alphabet = edit_alphabet(s_edit_target);
    s_edit_buf[s_edit_len++] = alphabet[0];
    s_edit_buf[s_edit_len] = '\0';
    s_edit_cursor = (uint8_t)(s_edit_len - 1u);
    s_edit_err = false;
    return true;
}

static void editor_finish(void)
{
    s_edit_buf[s_edit_len] = '\0';
    if (s_edit_target == EDIT_BSSID) {
        uint8_t mac[6];
        if (!parse_mac(s_edit_buf, mac)) {
            s_edit_err = true;
            AKN_LOGW("wps", "manual bssid rejected");
            akn_buzzer_reject();
            invalidate_all();
            return;
        }
        memcpy(s_manual_bssid, mac, 6u);
        AKN_LOGI("wps", "manual bssid set");
        s_mode = s_edit_origin;
    } else {
        bool trivial = false;
        if (s_edit_len != WPS_PIN_LEN ||
            wps_pin_validate(s_edit_buf, s_edit_len, &trivial) != AKN_OK) {
            s_edit_err = true;
            AKN_LOGW("wps", "pin checksum rejected");
            akn_buzzer_reject();
            invalidate_all();
            return;
        }
        (void)trivial;
        memcpy(s_pin, s_edit_buf, WPS_PIN_LEN);
        s_pin[WPS_PIN_LEN] = '\0';
        s_pin_set = true;
        AKN_LOGI("wps", "single pin valid");
        s_mode = s_edit_origin;
    }
    invalidate_all();
    akn_buzzer_click();
}

static void editor_display(char *out, size_t n)
{
    size_t o = 0u;
    for (size_t i = 0u; i < s_edit_len && o + 5u < n; i++) {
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
    if (s_edit_cursor == s_edit_len && o + 5u < n) {
        out[o++] = '[';
        out[o++] = '_';
        out[o++] = ']';
    }
    out[o] = '\0';
}

static void render_editor(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    char line[96];
    char disp[64];
    if (s_edit_target == EDIT_BSSID) {
        draw_line(s, x, y, cols, "BSSID (17 chars)", AKN_THEME_ACCENT);
    } else {
        draw_line(s, x, y, cols, "WPS PIN (8 digits)", AKN_THEME_ACCENT);
    }
    y = (int16_t)(y + 14);
    editor_display(disp, sizeof disp);
    draw_line(s, x, y, cols, disp, AKN_THEME_FG);
    y = (int16_t)(y + 16);
    (void)snprintf(line, sizeof line, "len %u/%u", (unsigned)s_edit_len,
                   (unsigned)s_edit_max);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 16);
    if (s_edit_err) {
        draw_line(s, x, y, cols,
                  s_edit_target == EDIT_PIN ? "8 digits + checksum needed" : "valid hex MAC needed",
                  AKN_THEME_ERROR);
    }
    y = (int16_t)(y + 16);
    draw_line(s, x, y, cols, "L/R move U/D char", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "OK add/del", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "BACK save/check", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    if (s_edit_target == EDIT_PIN) {
        draw_line(s, x, y, cols, "8th digit is checksum", AKN_THEME_FG);
    } else {
        draw_line(s, x, y, cols, "xx:xx:xx:xx:xx:xx", AKN_THEME_FG);
    }
}

/* ---- running screen ---------------------------------------------------------------------- */

static const char *stage_label(wps_air_state_t st)
{
    switch (st) {
        case WPS_AIR_STATE_IDLE:
            return "idle";
        case WPS_AIR_STATE_AUTH:
            return "auth";
        case WPS_AIR_STATE_ASSOC:
            return "assoc";
        case WPS_AIR_STATE_EAPOL_START:
            return "EAPOL start";
        case WPS_AIR_STATE_IDENTITY:
            return "EAP ID";
        case WPS_AIR_STATE_M1_SENT:
            return "M1/M2";
        case WPS_AIR_STATE_M3_SENT:
            return "M3/M4";
        case WPS_AIR_STATE_M5_SENT:
            return "M5/M6";
        case WPS_AIR_STATE_M7_SENT:
            return "M7/M8";
        case WPS_AIR_STATE_DONE:
            return "M8 done";
        case WPS_AIR_STATE_FAILED:
            return "failed";
        case WPS_AIR_STATE_STOPPED:
            return "stopped";
    }
    return "idle";
}

static const char *result_str(result_kind_t r)
{
    switch (r) {
        case RES_NONE:
            return "none";
        case RES_DONE:
            return "done";
        case RES_LOCKED:
            return "locked";
        case RES_NACK:
            return "nack";
        case RES_TIMEOUT:
            return "timeout";
        case RES_EXHAUSTED:
            return "exhausted";
        case RES_STOPPED:
            return "stopped";
        case RES_ERROR:
            return "error";
    }
    return "none";
}

static uint32_t retry_seconds(uint32_t ms)
{
    return (ms + 999u) / 1000u;
}

static const char *fail_reason_text(wps_air_fail_reason_t r)
{
    switch (r) {
        case WPS_AIR_REASON_NONE:
            return "none";
        case WPS_AIR_REASON_NACK:
            return "nack";
        case WPS_AIR_REASON_EAP_FAILURE:
            return "eap failure";
        case WPS_AIR_REASON_R_HASH_MISMATCH:
            return "r-hash mismatch";
        case WPS_AIR_REASON_CONFIG_ERROR:
            return "config error";
        case WPS_AIR_REASON_TIMEOUT:
            return "timeout";
        case WPS_AIR_REASON_TX:
            return "tx error";
        case WPS_AIR_REASON_RNG:
            return "rng error";
        case WPS_AIR_REASON_CRYPTO:
            return "crypto error";
        case WPS_AIR_REASON_AUTHENTICATOR:
            return "authenticator error";
        case WPS_AIR_REASON_MALFORMED:
            return "malformed frame";
        case WPS_AIR_REASON_STATUS:
            return "status error";
        case WPS_AIR_REASON_CREDENTIAL:
            return "credential error";
        case WPS_AIR_REASON_STOPPED:
            return "stopped";
    }
    return "none";
}

static void render_running(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    char line[112];
    char ssid[WIFI_AP_SSID_MAX + 1u];

    (void)snprintf(line, sizeof line, "WPS %s ch=%u",
                   s_run_mode == WPS_MODE_SINGLE ? "single" : "split",
                   (unsigned)s_run_target.channel);
    draw_line(s, x, y, cols, line, AKN_THEME_ACCENT);
    y = (int16_t)(y + 12);
    if (s_run_target.ssid_len == 0u) {
        (void)snprintf(ssid, sizeof ssid, "(manual)");
    } else {
        ssid_to_text(s_run_target.ssid, s_run_target.ssid_len, ssid, sizeof ssid);
    }
    (void)snprintf(line, sizeof line, "SSID %s", ssid);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    char bssid[20];
    mac_text(s_run_target.bssid, bssid, sizeof bssid);
    (void)snprintf(line, sizeof line, "BSSID %s", bssid);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "stage %s", stage_label(s_status.stage));
    draw_line(s, x, y, cols, line, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    (void)snprintf(line, sizeof line, "attempts %lu", (unsigned long)s_status.attempted);
    draw_line(s, x, y, cols, line, AKN_THEME_FG);
    y = (int16_t)(y + 12);

    if (s_run_mode == WPS_MODE_SPLIT) {
        uint32_t first = s_status.phase == WPS_SCAN_PHASE_SECOND ? WPS_SCAN_FIRST_CANDIDATES
                                                                 : s_status.candidate_index;
        uint32_t second =
            s_status.phase == WPS_SCAN_PHASE_SECOND ? s_status.candidate_index : 0u;
        if (first > WPS_SCAN_FIRST_CANDIDATES) {
            first = WPS_SCAN_FIRST_CANDIDATES;
        }
        if (second > WPS_SCAN_SECOND_CANDIDATES) {
            second = WPS_SCAN_SECOND_CANDIDATES;
        }
        (void)snprintf(line, sizeof line, "first %lu/10000", (unsigned long)first);
        draw_line(s, x, y, cols, line, AKN_THEME_FG);
        y = (int16_t)(y + 12);
        (void)snprintf(line, sizeof line, "second %lu/1000", (unsigned long)second);
        draw_line(s, x, y, cols, line, AKN_THEME_FG);
        y = (int16_t)(y + 12);
        (void)snprintf(line, sizeof line, "fails %u/3 lockouts %u/3",
                       (unsigned)s_status.consecutive_failures,
                       (unsigned)s_status.lockout_count);
        draw_line(s, x, y, cols, line, AKN_THEME_FG);
        y = (int16_t)(y + 12);
        if (s_status.phase == WPS_SCAN_PHASE_SECOND || s_status.first_half != 0u) {
            draw_line(s, x, y, cols, "first half found", AKN_THEME_ACTIVE);
        }
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, "PIN ********", AKN_THEME_FG);
        y = (int16_t)(y + 12);
    } else {
        draw_line(s, x, y, cols, "single PIN ********", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, "PIN ********", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        draw_line(s, x, y, cols, "3 wrong PINs can lock WPS", AKN_THEME_FG);
        y = (int16_t)(y + 12);
        y = (int16_t)(y + 12);
    }
    if (s_status.ap_locked) {
        draw_line(s, x, y, cols, "router WPS locked", AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
    } else if (s_status.retry_after_ms > 0u) {
        (void)snprintf(line, sizeof line, "retry after %lu s",
                       (unsigned long)retry_seconds(s_status.retry_after_ms));
        draw_line(s, x, y, cols, line, AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
    } else if (s_status.last_reason == WPS_AIR_REASON_NACK) {
        draw_line(s, x, y, cols, "last: NACK", AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
    } else if (s_status.last_outcome == WPS_AIR_OUTCOME_TIMEOUT) {
        draw_line(s, x, y, cols, "last: timeout", AKN_THEME_ERROR);
        y = (int16_t)(y + 12);
    }
    draw_line(s, x, y, cols, "BACK stops now", AKN_THEME_FG);
    setup_footer(s, c, "lab owned AP only", "PIN/PSK not logged");
}

/* ---- result / saved screens -------------------------------------------------------------- */

static void res_add(res_line_t *lines, size_t *n, uint16_t fg, const char *fmt, ...)
{
    if (*n >= RESULT_LINE_MAX) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    (void)vsnprintf(lines[*n].text, sizeof lines[*n].text, fmt, ap);
    va_end(ap);
    lines[*n].fg = fg;
    (*n)++;
}

static void res_add_wrapped(res_line_t *lines, size_t *n, uint16_t fg, const char *prefix,
                            const char *value, int16_t cols)
{
    size_t plen = strlen(prefix);
    size_t chunk = (cols > (int16_t)plen) ? (size_t)(cols - (int16_t)plen) : 8u;
    if (chunk < 4u) {
        chunk = 4u;
    }
    const char *p = value;
    size_t vlen = strlen(value);
    if (vlen == 0u) {
        res_add(lines, n, fg, "%s-", prefix);
        return;
    }
    bool first = true;
    while (*p != '\0' && *n < RESULT_LINE_MAX) {
        size_t take = strlen(p);
        if (take > chunk) {
            take = chunk;
        }
        if (first) {
            res_add(lines, n, fg, "%s%.*s", prefix, (int)take, p);
            first = false;
        } else {
            char pad[16];
            size_t padn = plen < sizeof pad - 1u ? plen : sizeof pad - 1u;
            memset(pad, ' ', padn);
            pad[padn] = '\0';
            res_add(lines, n, fg, "%s%.*s", pad, (int)take, p);
        }
        p += take;
    }
}

static void build_result_lines(res_line_t *lines, size_t *n, int16_t cols)
{
    *n = 0u;
    switch (s_result) {
        case RES_DONE: {
            res_add(lines, n, AKN_THEME_ACTIVE, "DONE: WPS PIN found");
            res_add(lines, n, AKN_THEME_FG, "PIN %s", s_res_pin);
            res_add_wrapped(lines, n, AKN_THEME_FG, "SSID ", s_res_ssid, cols);
            res_add_wrapped(lines, n, AKN_THEME_FG, "PSK ", s_res_psk, cols);
            res_add(lines, n, AKN_THEME_FG, "auth 0x%04x encr 0x%04x", (unsigned)s_res_auth,
                    (unsigned)s_res_encr);
            res_add(lines, n, AKN_THEME_FG, "attempts %lu",
                    (unsigned long)s_result_attempts);
            break;
        }
        case RES_LOCKED:
            res_add(lines, n, AKN_THEME_ERROR,
                    s_result_ap_locked ? "LOCKED: router WPS locked" : "LOCKED: max lockouts");
            res_add(lines, n, AKN_THEME_FG, "attempts %lu",
                    (unsigned long)s_result_attempts);
            if (s_result_retry_ms > 0u) {
                res_add(lines, n, AKN_THEME_FG, "retry after %lu s",
                        (unsigned long)retry_seconds(s_result_retry_ms));
            }
            res_add(lines, n, AKN_THEME_FG, "3 wrong PINs can lock WPS");
            break;
        case RES_NACK:
            res_add(lines, n, AKN_THEME_ERROR, "NACK: router rejected PIN");
            res_add(lines, n, AKN_THEME_FG, "attempts %lu",
                    (unsigned long)s_result_attempts);
            if (s_result_retry_ms > 0u) {
                res_add(lines, n, AKN_THEME_FG, "retry after %lu s",
                        (unsigned long)retry_seconds(s_result_retry_ms));
            }
            res_add(lines, n, AKN_THEME_FG, "3 wrong PINs can lock WPS");
            break;
        case RES_TIMEOUT:
            res_add(lines, n, AKN_THEME_ERROR, "TIMEOUT: no response");
            res_add(lines, n, AKN_THEME_FG, "no WPS reply (5 s bound)");
            res_add(lines, n, AKN_THEME_FG, "attempts %lu",
                    (unsigned long)s_result_attempts);
            if (s_result_retry_ms > 0u) {
                res_add(lines, n, AKN_THEME_FG, "retry after %lu s",
                        (unsigned long)retry_seconds(s_result_retry_ms));
            }
            res_add(lines, n, AKN_THEME_FG, "check channel/signal");
            break;
        case RES_EXHAUSTED:
            res_add(lines, n, AKN_THEME_ERROR, "EXHAUSTED: no PIN found");
            res_add(lines, n, AKN_THEME_FG, "split space 10000+1000");
            res_add(lines, n, AKN_THEME_FG, "attempts %lu",
                    (unsigned long)s_result_attempts);
            break;
        case RES_STOPPED:
            res_add(lines, n, AKN_THEME_ACCENT, "STOPPED: user stopped");
            res_add(lines, n, AKN_THEME_FG, "attempts %lu",
                    (unsigned long)s_result_attempts);
            res_add(lines, n, AKN_THEME_FG, "radio closed");
            break;
        case RES_ERROR:
            res_add(lines, n, AKN_THEME_ERROR, "ERROR: WPS attempt failed");
            res_add(lines, n, AKN_THEME_FG, "reason %s",
                    fail_reason_text(s_status.last_reason));
            res_add(lines, n, AKN_THEME_FG, "attempts %lu",
                    (unsigned long)s_result_attempts);
            break;
        case RES_NONE:
            res_add(lines, n, AKN_THEME_FG, "NO RESULT");
            break;
    }
}

static void render_result(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    res_line_t lines[RESULT_LINE_MAX];
    size_t n = 0u;
    build_result_lines(lines, &n, cols);
    int16_t y = (int16_t)(c.y + 4);
    for (size_t i = 0u; i < n; i++) {
        draw_line(s, x, y, cols, lines[i].text, lines[i].fg);
        y = (int16_t)(y + 12);
    }
    int16_t fy = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    if (s_result == RES_DONE) {
        draw_line(s, x, (int16_t)(fy - 12), cols, "OK: Save  BACK: target", AKN_THEME_ACCENT);
    } else {
        draw_line(s, x, (int16_t)(fy - 12), cols, "OK/BACK: target", AKN_THEME_ACCENT);
    }
    draw_line(s, x, fy, cols, "PIN/PSK not logged", AKN_THEME_FG);
}

static void render_saved(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t cols = (int16_t)((c.w - 2 * AKN_THEME_TEXT_X) / gfx_font_mono10.w);
    int16_t y = (int16_t)(c.y + 4);
    draw_line(s, x, y, cols, "SAVED: WPS result", AKN_THEME_ACTIVE);
    y = (int16_t)(y + 14);
    draw_line(s, x, y, cols, s_saved_path, AKN_THEME_ACTIVE);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "PIN/SSID/PSK stored", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "authorised test record", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "keep this file private", AKN_THEME_FG);
    y = (int16_t)(y + 12);
    draw_line(s, x, y, cols, "PIN/PSK were not logged", AKN_THEME_FG);
    int16_t fy = (int16_t)(c.y + c.h - gfx_font_mono10.h - 2);
    draw_line(s, x, (int16_t)(fy - 12), cols, "OK/BACK: target", AKN_THEME_ACCENT);
    draw_line(s, x, fy, cols, "authorised lab only", AKN_THEME_FG);
}

/* ---- start / stop / save ----------------------------------------------------------------- */

static void manual_to_target(wps_target_t *t)
{
    memset(t, 0, sizeof(*t));
    memcpy(t->bssid, s_manual_bssid, 6u);
    t->channel = s_manual_channel;
    t->manual = true;
    const wifi_ap_t *ap = survey_find_ap(&s_survey, s_manual_bssid);
    if (ap != NULL && ap->ssid_len > 0u && ap->ssid_len <= 32u) {
        memcpy(t->ssid, ap->ssid, ap->ssid_len);
        t->ssid_len = ap->ssid_len;
    }
}

static void finish_run(void)
{
    akn_wps_air_port_status(&s_status);
    wipe_result();
    s_result_attempts = s_status.attempted;
    s_result_retry_ms = s_status.retry_after_ms;
    s_result_ap_locked =
        s_status.ap_locked || s_status.last_reason == WPS_AIR_REASON_CONFIG_ERROR;
    if (s_status.state == AKN_WPS_AIR_PORT_FOUND && s_status.have_result) {
        memcpy(s_res_pin, s_status.pin, sizeof s_res_pin);
        memcpy(s_res_ssid, s_status.ssid, sizeof s_res_ssid);
        memcpy(s_res_psk, s_status.psk, sizeof s_res_psk);
        s_res_auth = s_status.auth_type;
        s_res_encr = s_status.encr_type;
        s_result = RES_DONE;
    } else if (s_status.state == AKN_WPS_AIR_PORT_LOCKED) {
        s_result = RES_LOCKED;
    } else if (s_status.state == AKN_WPS_AIR_PORT_STOPPED) {
        s_result = RES_STOPPED;
    } else if (s_status.state == AKN_WPS_AIR_PORT_EXHAUSTED) {
        if (s_status.last_outcome == WPS_AIR_OUTCOME_TIMEOUT ||
            s_status.last_reason == WPS_AIR_REASON_TIMEOUT) {
            s_result = RES_TIMEOUT;
        } else if (s_status.last_reason == WPS_AIR_REASON_NACK ||
                   s_status.last_reason == WPS_AIR_REASON_EAP_FAILURE ||
                   (s_run_mode == WPS_MODE_SINGLE &&
                    s_status.last_outcome == WPS_AIR_OUTCOME_PIN_FAILED)) {
            s_result = RES_NACK;
        } else {
            s_result = RES_EXHAUSTED;
        }
    } else if (s_status.state == AKN_WPS_AIR_PORT_ERROR) {
        s_result = (s_status.last_outcome == WPS_AIR_OUTCOME_TIMEOUT ||
                    s_status.last_reason == WPS_AIR_REASON_TIMEOUT)
                       ? RES_TIMEOUT
                       : RES_ERROR;
    } else {
        s_result = RES_ERROR;
    }
    akn_wps_air_port_close();
    s_port_open = false;
    wps_tick_stop();
    wipe_pin();
    s_mode = MODE_RESULT;
    AKN_LOGI("wps", "done result=%s attempts=%lu retry=%lu", result_str(s_result),
             (unsigned long)s_result_attempts, (unsigned long)s_result_retry_ms);
    invalidate_all();
}

static void step_scan(void)
{
    if (s_mode != MODE_RUNNING) {
        return;
    }
    bool running = akn_wps_air_port_step();
    akn_wps_air_port_status(&s_status);
    if (!running) {
        finish_run();
        return;
    }
    invalidate_all();
}

static void stop_user(void)
{
    if (s_mode != MODE_RUNNING) {
        return;
    }
    AKN_LOGI("wps", "stop requested");
    akn_wps_air_port_stop();
    akn_wps_air_port_status(&s_status);
    finish_run();
}

static void start_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("wps", "start cancelled");
        return;
    }
    if (s_target.channel < AKN_WPS_AIR_CHANNEL_MIN ||
        s_target.channel > AKN_WPS_AIR_CHANNEL_MAX) {
        alert("Invalid target", "Channel must be 1..14.");
        return;
    }
    if (s_wps_mode == WPS_MODE_SINGLE) {
        bool trivial = false;
        if (!s_pin_set || wps_pin_validate(s_pin, WPS_PIN_LEN, &trivial) != AKN_OK) {
            alert("PIN required", "Enter an 8-digit WPS PIN.");
            return;
        }
        (void)trivial;
    }
    if (s_wifi_started) {
        akn_wifi_stop(); /* single radio: the survey listener yields */
        s_wifi_started = false;
    }
    akn_err_t err = akn_wps_air_port_open(s_target.bssid, s_target.channel);
    if (err != AKN_OK) {
        AKN_LOGW("wps", "port unavailable: %s", akn_err_str(err));
        alert("WPS port unavailable", "Radio port could not be opened.");
        s_wifi_started = akn_wifi_start() == AKN_OK;
        return;
    }
    s_port_open = true;
    akn_wps_air_port_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    memcpy(cfg.ssid, s_target.ssid, s_target.ssid_len);
    cfg.ssid_len = s_target.ssid_len;
    cfg.include_m7_settings = false;
    if (s_wps_mode == WPS_MODE_SINGLE) {
        err = akn_wps_air_port_start_single(&cfg, s_pin);
    } else {
        err = akn_wps_air_port_start(&cfg);
    }
    if (err != AKN_OK) {
        akn_wps_air_port_close();
        s_port_open = false;
        AKN_LOGW("wps", "start failed: %s", akn_err_str(err));
        alert_error("WPS error", "start failed", err);
        s_wifi_started = akn_wifi_start() == AKN_OK;
        return;
    }
    err = wps_tick_start();
    if (err != AKN_OK) {
        akn_wps_air_port_close();
        s_port_open = false;
        AKN_LOGW("wps", "timer failed: %s", akn_err_str(err));
        alert_error("Timer error", "timer failed", err);
        s_wifi_started = akn_wifi_start() == AKN_OK;
        return;
    }
    s_run_mode = s_wps_mode;
    s_run_target = s_target;
    s_status = (akn_wps_air_port_status_t){0};
    s_mode = MODE_RUNNING;
    AKN_LOGI("wps", "start mode=%s ch=%u", s_run_mode == WPS_MODE_SINGLE ? "single" : "split",
             (unsigned)s_run_target.channel);
    invalidate_all();
    akn_buzzer_click();
}

static void ask_start(void)
{
    if (s_wps_mode == WPS_MODE_SINGLE && !s_pin_set) {
        alert("PIN required", "Enter an 8-digit WPS PIN.");
        return;
    }
    char ssid[WIFI_AP_SSID_MAX + 1u];
    if (s_target.ssid_len == 0u) {
        (void)snprintf(ssid, sizeof ssid, "(manual)");
    } else {
        ssid_to_text(s_target.ssid, s_target.ssid_len, ssid, sizeof ssid);
    }
    char bssid[20];
    mac_text(s_target.bssid, bssid, sizeof bssid);
    char msg[160];
    const char *mode_line = s_wps_mode == WPS_MODE_SINGLE ? "single ******** 3f/30s"
                                                           : "split 10000+1000 3f/30s";
    (void)snprintf(msg, sizeof msg, "SSID %.10s ch=%u\nBSSID %s\n%s\nowned/authorised AP only",
                   ssid, (unsigned)s_target.channel, bssid, mode_line);
    AKN_LOGI("wps", "confirm mode=%s ch=%u", s_wps_mode == WPS_MODE_SINGLE ? "single" : "split",
             (unsigned)s_target.channel);
    (void)akn_ui_dialog_confirm("Start WPS PIN?", msg, start_confirmed, NULL);
}

static void save_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("wps", "save cancelled");
        return;
    }
    wps_store_result_t rec;
    memset(&rec, 0, sizeof rec);
    memcpy(rec.pin, s_res_pin, sizeof rec.pin);
    memcpy(rec.ssid, s_res_ssid, sizeof rec.ssid);
    memcpy(rec.psk, s_res_psk, sizeof rec.psk);
    memcpy(rec.bssid, s_run_target.bssid, 6u);
    rec.channel = s_run_target.channel;
    rec.auth_type = s_res_auth;
    rec.encr_type = s_res_encr;
    rec.attempted = s_result_attempts;
    rec.single_mode = s_run_mode == WPS_MODE_SINGLE;
    char path[WPS_STORE_PATH_MAX + 1u];
    uint32_t index = 0u;
    akn_err_t err = wps_store_save(&rec, path, sizeof path, &index);
    if (err != AKN_OK) {
        AKN_LOGW("wps", "save failed: %s", akn_err_str(err));
        alert_error("Save error", "write failed", err);
        return;
    }
    memset(s_saved_path, 0, sizeof s_saved_path);
    (void)snprintf(s_saved_path, sizeof s_saved_path, "%s", path);
    AKN_LOGI("wps", "saved index=%lu", (unsigned long)index);
    s_mode = MODE_SAVED;
    invalidate_all();
    akn_buzzer_click();
}

static void ask_save(void)
{
    if (s_result != RES_DONE || s_res_pin[0] == '\0') {
        return;
    }
    AKN_LOGI("wps", "save confirm");
    (void)akn_ui_dialog_confirm("Save WPS result?",
                                "captures/wps_result_NNNN.txt\nPIN/SSID/PSK in plain text\n"
                                "authorised test only\nkeep this file private",
                                save_confirmed, NULL);
}

static void return_to_target(void)
{
    if (s_port_open) {
        akn_wps_air_port_stop();
        akn_wps_air_port_close();
        s_port_open = false;
    }
    wps_tick_stop();
    wipe_result();
    wipe_pin();
    s_edit_err = false;
    s_manual_row = 0u;
    s_mode_row = 0u;
    if (!s_wifi_started) {
        s_wifi_started = akn_wifi_start() == AKN_OK;
    }
    survey_refresh();
    s_mode = MODE_TARGET;
    s_target_sel = 0u;
    s_target_top = 0u;
    AKN_LOGI("wps", "back to target");
    invalidate_all();
}

/* ---- input handling ---------------------------------------------------------------------- */

static void target_move(int dir)
{
    size_t total = s_target_count + 1u;
    if (dir > 0) {
        s_target_sel = (s_target_sel + 1u) % total;
    } else {
        s_target_sel = (s_target_sel + total - 1u) % total;
    }
    if (s_target_sel < s_target_top) {
        s_target_top = s_target_sel;
    } else if (s_target_sel >= s_target_top + TARGET_VISIBLE_ROWS) {
        s_target_top = s_target_sel - TARGET_VISIBLE_ROWS + 1u;
    }
    invalidate_all();
    akn_buzzer_click();
}

static void manual_move(int dir)
{
    s_manual_row = (dir > 0) ? (s_manual_row + 1u) % 3u : (s_manual_row + 2u) % 3u;
    invalidate_all();
    akn_buzzer_click();
}

static void manual_adjust(int dir)
{
    if (s_manual_row != 1u) {
        akn_buzzer_reject();
        return;
    }
    if (dir > 0) {
        s_manual_channel = (s_manual_channel >= AKN_WPS_AIR_CHANNEL_MAX)
                               ? (uint8_t)AKN_WPS_AIR_CHANNEL_MIN
                               : (uint8_t)(s_manual_channel + 1u);
    } else {
        s_manual_channel = (s_manual_channel <= AKN_WPS_AIR_CHANNEL_MIN)
                               ? (uint8_t)AKN_WPS_AIR_CHANNEL_MAX
                               : (uint8_t)(s_manual_channel - 1u);
    }
    AKN_LOGI("wps", "manual channel %u", (unsigned)s_manual_channel);
    invalidate_all();
    akn_buzzer_click();
}

static void mode_move(int dir)
{
    s_mode_row = (dir > 0) ? (s_mode_row + 1u) % 3u : (s_mode_row + 2u) % 3u;
    invalidate_all();
    akn_buzzer_click();
}

static void mode_toggle(void)
{
    s_wps_mode = (s_wps_mode == WPS_MODE_SINGLE) ? WPS_MODE_SPLIT : WPS_MODE_SINGLE;
    AKN_LOGI("wps", "mode %s", s_wps_mode == WPS_MODE_SINGLE ? "single" : "split");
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

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type == AKN_EVT_TICK) {
        if (s_mode == MODE_RUNNING) {
            step_scan();
            return true;
        }
        return false;
    }
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_DIAG_SAMPLE) {
        if (s_mode == MODE_TARGET && s_wifi_started) {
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
        return true;
    }
    if (s_mode == MODE_BSSID_EDIT || s_mode == MODE_PIN_EDIT) {
        return edit_event(e);
    }
    if (s_mode == MODE_RESULT) {
        if (e->key.action == AKN_KEY_SHORT && key == AKN_KEY_OK) {
            if (s_result == RES_DONE) {
                ask_save();
            } else {
                return_to_target();
            }
        } else if (e->key.action == AKN_KEY_SHORT && key == AKN_KEY_BACK) {
            return_to_target();
        }
        return true;
    }
    if (s_mode == MODE_SAVED) {
        if (e->key.action == AKN_KEY_SHORT && (key == AKN_KEY_OK || key == AKN_KEY_BACK)) {
            return_to_target();
        }
        return true;
    }
    if (key == AKN_KEY_UP || key == AKN_KEY_DOWN) {
        if (!press_or_repeat) {
            return true;
        }
        int dir = key == AKN_KEY_DOWN ? 1 : -1;
        switch (s_mode) {
            case MODE_TARGET:
                target_move(dir);
                break;
            case MODE_MANUAL:
                manual_move(dir);
                break;
            case MODE_MODE:
                mode_move(dir);
                break;
            case MODE_WARN:
            case MODE_BSSID_EDIT:
            case MODE_PIN_EDIT:
            case MODE_RUNNING:
            case MODE_RESULT:
            case MODE_SAVED:
                break;
        }
        return true;
    }
    if (key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) {
        if (!press_or_repeat) {
            return true;
        }
        int dir = key == AKN_KEY_RIGHT ? 1 : -1;
        if (s_mode == MODE_MANUAL) {
            manual_adjust(dir);
        } else if (s_mode == MODE_MODE && s_mode_row == 0u) {
            mode_toggle();
        } else if (s_mode == MODE_TARGET || s_mode == MODE_MODE) {
            akn_buzzer_reject();
        }
        return true;
    }
    if (key == AKN_KEY_OK) {
        if (e->key.action != AKN_KEY_SHORT) {
            return true;
        }
        switch (s_mode) {
            case MODE_WARN:
                survey_refresh();
                s_mode = MODE_TARGET;
                s_target_sel = 0u;
                s_target_top = 0u;
                AKN_LOGI("wps", "target open aps=%u", (unsigned)s_target_count);
                invalidate_all();
                akn_buzzer_click();
                break;
            case MODE_TARGET:
                if (s_target_sel < s_target_count) {
                    s_target = s_targets[s_target_sel];
                    s_mode = MODE_MODE;
                    s_mode_row = 0u;
                    AKN_LOGI("wps", "target selected idx=%u ch=%u",
                             (unsigned)s_target_sel, (unsigned)s_target.channel);
                } else {
                    s_mode = MODE_MANUAL;
                    s_manual_row = 0u;
                    AKN_LOGI("wps", "manual target open ch=%u",
                             (unsigned)s_manual_channel);
                }
                invalidate_all();
                akn_buzzer_click();
                break;
            case MODE_MANUAL:
                if (s_manual_row == 0u) {
                    editor_open(EDIT_BSSID);
                } else if (s_manual_row == 1u) {
                    manual_adjust(1);
                } else {
                    manual_to_target(&s_target);
                    s_mode = MODE_MODE;
                    s_mode_row = 0u;
                    AKN_LOGI("wps", "manual target ch=%u", (unsigned)s_target.channel);
                    invalidate_all();
                    akn_buzzer_click();
                }
                break;
            case MODE_MODE:
                if (s_mode_row == 0u) {
                    mode_toggle();
                } else if (s_mode_row == 1u) {
                    if (s_wps_mode == WPS_MODE_SINGLE) {
                        editor_open(EDIT_PIN);
                    } else {
                        akn_buzzer_reject();
                    }
                } else {
                    ask_start();
                }
                break;
            case MODE_BSSID_EDIT:
            case MODE_PIN_EDIT:
            case MODE_RUNNING:
            case MODE_RESULT:
            case MODE_SAVED:
                break;
        }
        return true;
    }
    if (key == AKN_KEY_BACK) {
        if (e->key.action != AKN_KEY_SHORT) {
            return true;
        }
        switch (s_mode) {
            case MODE_WARN:
                return false; /* pop app; on_stop closes everything */
            case MODE_TARGET:
                return false;
            case MODE_MANUAL:
                s_mode = MODE_TARGET;
                invalidate_all();
                break;
            case MODE_MODE:
                s_mode = MODE_TARGET;
                invalidate_all();
                break;
            case MODE_BSSID_EDIT:
            case MODE_PIN_EDIT:
            case MODE_RUNNING:
            case MODE_RESULT:
            case MODE_SAVED:
                break;
        }
        return true;
    }
    return true;
}

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    switch (s_mode) {
        case MODE_WARN:
            render_warn(s);
            break;
        case MODE_TARGET:
            render_target(s);
            break;
        case MODE_MANUAL:
            render_manual(s);
            break;
        case MODE_BSSID_EDIT:
        case MODE_PIN_EDIT:
            render_editor(s);
            break;
        case MODE_MODE:
            render_mode(s);
            break;
        case MODE_RUNNING:
            render_running(s);
            break;
        case MODE_RESULT:
            render_result(s);
            break;
        case MODE_SAVED:
            render_saved(s);
            break;
    }
}

/* ---- app lifecycle ----------------------------------------------------------------------- */

static akn_err_t app_on_start(void **state)
{
    (void)state;
    memset(&s_survey, 0, sizeof s_survey);
    memset(s_targets, 0, sizeof s_targets);
    memset(&s_target, 0, sizeof s_target);
    memset(&s_run_target, 0, sizeof s_run_target);
    memset(&s_status, 0, sizeof s_status);
    memset(&s_screen, 0, sizeof s_screen);
    s_screen = (akn_screen_t){
        .name = "WPS: PIN",
        .on_event = app_event,
        .on_render = app_render,
        .state = NULL,
    };
    wipe_result();
    wipe_pin();
    s_mode = MODE_WARN;
    s_wifi_started = false;
    s_target_count = 0u;
    s_target_sel = 0u;
    s_target_top = 0u;
    memset(s_manual_bssid, 0x00, 6u);
    s_manual_bssid[0] = 0x00u;
    s_manual_bssid[1] = 0x11u;
    s_manual_bssid[2] = 0x22u;
    s_manual_bssid[3] = 0x33u;
    s_manual_bssid[4] = 0x44u;
    s_manual_bssid[5] = 0x55u;
    s_manual_channel = 6u;
    s_manual_row = 0u;
    s_edit_len = 0u;
    s_edit_cursor = 0u;
    s_edit_max = 0u;
    s_edit_target = EDIT_NONE;
    s_edit_err = false;
    s_wps_mode = WPS_MODE_SPLIT;
    s_mode_row = 0u;
    s_run_mode = WPS_MODE_SPLIT;
    s_port_open = false;
    memset(s_saved_path, 0, sizeof s_saved_path);

    akn_diag_log_memory("wps-open");
    AKN_LOGI("wps", "start");
    s_wifi_started = akn_wifi_start() == AKN_OK;
    survey_refresh();
    AKN_LOGI("wps", "open aps=%u wifi=%s", (unsigned)s_target_count,
             s_wifi_started ? "scan" : "off");
    return AKN_OK;
}

static void app_on_stop(void *state)
{
    (void)state;
    if (s_mode == MODE_RUNNING) {
        akn_wps_air_port_stop();
    }
    if (s_port_open) {
        akn_wps_air_port_close();
        s_port_open = false;
    }
    wps_tick_stop();
    if (s_wifi_started) {
        akn_wifi_stop();
        s_wifi_started = false;
    }
    wipe_result();
    wipe_pin();
    memset(s_res_psk, 0, sizeof s_res_psk);
    akn_diag_log_memory("wps-close");
    AKN_LOGI("wps", "closed");
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_screen;
}

const akn_app_t app_wps = {
    .id = "wps",
    .title = "WPS: PIN",
    .category = "WiFi",
    .on_start = app_on_start,
    .on_stop = app_on_stop,
    .screen = app_screen,
    .caps_required = 0,
};
