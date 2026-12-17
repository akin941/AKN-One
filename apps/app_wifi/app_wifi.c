/*
 * app_wifi.c — the Wi-Fi/BLE analysis app (TASKS.md AKN-1007/1008, ADR-0027…0030,
 * ADR-0033; AKN-0005, ADR-0056). Receive-only survey of the onboard radios: start
 * the Wi-Fi promiscuous scan and the BLE observer on entry (lazy bring-up,
 * ADR-0028), show the live AP / frame and BLE-device counts, the AP list with
 * SSID/BSSID/channel/RSSI/band/PHY/first-last seen, a per-AP security summary
 * (RSN/WPA cipher/AKM/PMF/WPS findings, phrased as observations), a channel/RSSI
 * history bar graph from the AKN-0004 history core, and stop both on exit. No
 * transmit control exists (ADR-0027 §3). Always available on the ESP32-S3, not
 * capability-gated (ADR-0030).
 *
 * Identifiers (BSSID, SSID, BLE address/name) are shown on the screen and saved
 * to the user's card only — console logs carry counts and header numbers, never
 * an identifier (SECURITY_SCOPE §2).
 */
#include <stdio.h>
#include <string.h>

#include "akn_ble.h"
#include "akn_app.h"
#include "akn_buzzer.h"
#include "akn_input.h"
#include "akn_diag.h"
#include "akn_event.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "akn_wifi.h"
#include "ble_svc.h"
#include "gfx_font.h"
#include "sec_audit.h"
#include "ui_dialog.h"
#include "ui_menu.h"
#include "wifiapp.h"

enum {
    ROW_WIFI = 0,
    ROW_APS,
    ROW_FRAMES,
    ROW_BLE,
    ROW_DEVICES,
    ROW_SAVE,
    ROW_HISTORY,
    ROW_COUNT
};

static const ui_menu_item_t k_items[ROW_COUNT] = {
    {.label = "Wi-Fi"}, {.label = "APs"},          {.label = "Frames"},
    {.label = "BLE"},   {.label = "Devices"},      {.label = "Save to card"},
    {.label = "History"},
};

#define LIST_MAX                                                                                   \
    (WIFI_SURVEY_MAX_BSSIDS > BLE_SVC_MAX_DEVICES ? WIFI_SURVEY_MAX_BSSIDS : BLE_SVC_MAX_DEVICES)

typedef enum { LIST_APS, LIST_DEVICES } list_kind_t;

static ui_menu_t s_menu;
static bool (*s_menu_event)(akn_screen_t *self, const akn_event_t *e);
static char s_val[ROW_COUNT][12];
static char s_last_log[64];

/* Snapshots of the services, taken on refresh so value() never locks. */
static wifi_survey_t s_survey;
static ble_svc_t s_ble;
static wifi_history_t s_history;
static bool s_wifi_up;
static bool s_ble_up;

/* The BLE device list screen (a snapshot taken when it opens; PSREM, linker.lf). */
static ui_menu_t s_list;
static bool (*s_list_event)(akn_screen_t *self, const akn_event_t *e);
static list_kind_t s_list_kind;
static ui_menu_item_t s_list_items[LIST_MAX];
static char s_list_label[LIST_MAX][20]; /* "Device 32" */
static char s_list_val[12];
static wifi_capture_t s_capture;

/* The AP list screen (custom so SSID/BSSID never enter a logged menu label). */
#define AP_ROW_H 30

static struct {
    akn_screen_t screen;
    size_t selected;
    size_t top;
} s_ap_sel;

static akn_screen_t s_history_screen;

/* The AP detail screen (status bar title "AP n", full multi-line view). */
static struct {
    akn_screen_t screen;
    size_t index;
    char title[16];
} s_ap_detail;

static uint32_t wifi_frames_total(void)
{
    uint32_t total = 0;
    for (size_t i = 0; i < WIFI_SURVEY_CHANNELS; i++) {
        total += s_survey.chan[i].frames;
    }
    return total;
}

static void alert(const char *title, const char *text)
{
    (void)akn_ui_dialog_alert(title, text, NULL, NULL);
}

static const char *value_of(size_t index, void *ctx)
{
    (void)ctx;
    switch (index) {
        case ROW_WIFI:
            return s_wifi_up ? "scan" : "off";
        case ROW_APS:
            (void)snprintf(s_val[ROW_APS], sizeof s_val[ROW_APS], "%u",
                           (unsigned)survey_ap_count(&s_survey));
            return s_val[ROW_APS];
        case ROW_FRAMES:
            (void)snprintf(s_val[ROW_FRAMES], sizeof s_val[ROW_FRAMES], "%lu",
                           (unsigned long)wifi_frames_total());
            return s_val[ROW_FRAMES];
        case ROW_BLE:
            return s_ble_up ? "scan" : "off";
        case ROW_DEVICES:
            (void)snprintf(s_val[ROW_DEVICES], sizeof s_val[ROW_DEVICES], "%u", s_ble.count);
            return s_val[ROW_DEVICES];
        case ROW_SAVE:
            return wifiapp_save_busy() ? "saving" : "";
        default:
            return "";
    }
}

/* Re-read the services and repaint; log a one-line summary when the radio states
 * or the AP/device counts change, so the survey is observable without a line per
 * frame. The summary is aggregate counts only — never an identifier (SECURITY_SCOPE §2). */
static void refresh(void)
{
    akn_wifi_survey_copy(&s_survey);
    akn_ble_devices_copy(&s_ble);
    s_wifi_up = akn_wifi_ready();
    s_ble_up = akn_ble_ready();
    akn_ui_invalidate(&s_menu.screen, akn_ui_content_rect());

    char key[64];
    (void)snprintf(key, sizeof key, "wifi=%s aps=%u ble=%s devices=%u", s_wifi_up ? "scan" : "off",
                   (unsigned)survey_ap_count(&s_survey), s_ble_up ? "scan" : "off", s_ble.count);
    if (strcmp(key, s_last_log) != 0) {
        (void)snprintf(s_last_log, sizeof s_last_log, "%s", key);
        AKN_LOGI("wifi", "survey %s frames=%lu", key, (unsigned long)wifi_frames_total());
    }
}

/* ---- the save (ADR-0033) ----------------------------------------------------------------- */

static void save_done(const wifiapp_saved_t *r)
{
    char msg[64];
    akn_diag_log_memory("wifi-save"); /* right after the card write and read-back */
    if (r->err == AKN_OK) {
        AKN_LOGI("wifi", "capture saved %s %lu B hash 0x%08lx read back match", r->name,
                   (unsigned long)r->bytes, (unsigned long)r->hash);
        (void)snprintf(msg, sizeof msg, "logs/%s", r->name);
        alert("Survey saved", msg);
    } else if (r->mismatch) {
        AKN_LOGW("wifi", "capture read-back mismatch %s", r->name);
        alert("Save failed", "The card did not read back what was written.");
    } else if (r->err == AKN_ERR_STATE) {
        AKN_LOGI("wifi", "capture refused (no card)");
        alert("No card", "Insert a card to save the survey.");
    } else {
        AKN_LOGW("wifi", "capture failed: %s", akn_err_str(r->err));
        alert("Save failed", akn_err_str(r->err));
    }
    akn_ui_invalidate(&s_menu.screen, akn_ui_content_rect());
}

static void save_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("wifi", "capture cancelled");
        return;
    }
    akn_err_t err = wifiapp_save_start();
    if (err != AKN_OK) {
        AKN_LOGW("wifi", "capture not started: %s", akn_err_str(err));
        alert("Save failed", akn_err_str(err));
        return;
    }
    AKN_LOGI("wifi", "capture start");
    akn_ui_invalidate(&s_menu.screen, akn_ui_content_rect());
}

static void save_ask(void)
{
    akn_storage_state_t state = akn_storage_state();
    if (wifiapp_save_busy()) {
        AKN_LOGI("wifi", "capture refused (busy)");
        return;
    }
    if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGI("wifi", "capture refused (%s)", akn_storage_state_str(state));
        alert("No card", "Insert a card to save the survey.");
        return;
    }
    (void)akn_ui_dialog_confirm("Save survey", "Write the Wi-Fi/BLE survey to logs/ on the card?",
                                  save_confirmed, NULL);
}

/* ---- AP detail (AKN-0005) ---------------------------------------------------------------- */

/* SSID bytes as printable ASCII; "(hidden)" for an empty/hidden SSID. */
static void ap_ssid_text(const wifi_ap_t *ap, char *out, size_t n)
{
    if (ap == NULL || ap->ssid_len == 0u || n == 0u) {
        (void)snprintf(out, n, "(hidden)");
        return;
    }
    size_t o = 0;
    for (uint8_t i = 0; i < ap->ssid_len && o + 1u < n; i++) {
        uint8_t c = ap->ssid[i];
        out[o++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '.';
    }
    out[o] = '\0';
}

/* Draw text wrapped into the panel width in the small font, line by line. */
static void draw_wrapped(gfx_surface_t *s, int16_t x, int16_t *y, const char *text, uint16_t fg,
                         int16_t max_w)
{
    const char *p = text;
    while (*p != '\0') {
        const char *next = NULL;
        size_t n = gfx_text_line(&gfx_font_mono10, p, max_w, &next);
        if (n == 0u) {
            break;
        }
        char line[96];
        if (n >= sizeof line) {
            n = sizeof line - 1u;
        }
        memcpy(line, p, n);
        line[n] = '\0';
        (void)gfx_text(s, &gfx_font_mono10, x, *y, line, fg, AKN_THEME_BG, true);
        *y = (int16_t)(*y + gfx_font_mono10.h + 2);
        if (next == p) {
            break;
        }
        p = next;
    }
}

static void ap_detail_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    const wifi_ap_t *ap = survey_ap_at(&s_survey, s_ap_detail.index);
    if (ap == NULL) {
        return;
    }
    int16_t x = AKN_THEME_TEXT_X;
    int16_t y = (int16_t)(c.y + 4);
    int16_t w = (int16_t)(c.w - 2 * AKN_THEME_TEXT_X);
    char ssid[WIFI_AP_SSID_MAX + 1u];
    char line[320];
    ap_ssid_text(ap, ssid, sizeof ssid);
    const uint8_t *b = ap->bssid;

    (void)snprintf(line, sizeof line, "SSID %s", ssid);
    draw_wrapped(s, x, &y, line, AKN_THEME_FG, w);
    (void)snprintf(line, sizeof line, "BSSID %02x:%02x:%02x:%02x:%02x:%02x", b[0], b[1], b[2],
                   b[3], b[4], b[5]);
    draw_wrapped(s, x, &y, line, AKN_THEME_FG, w);
    (void)snprintf(line, sizeof line, "ch%u 2.4GHz %s %ddBm", (unsigned)ap->channel,
                   wifi_phy_str((wifi_phy_t)ap->phy), (int)ap->rssi_last);
    draw_wrapped(s, x, &y, line, AKN_THEME_FG, w);
    (void)snprintf(line, sizeof line, "first=%llus last=%llus frames=%lu",
                   (unsigned long long)(ap->first_seen_us / 1000000ull),
                   (unsigned long long)(ap->last_seen_us / 1000000ull),
                   (unsigned long)ap->frames);
    draw_wrapped(s, x, &y, line, AKN_THEME_FG, w);
    y = (int16_t)(y + 4);

    if (ap->sec_valid) {
        const sec_audit_t *a = &ap->sec;
        char ciphers[96];
        char akms[160];
        char findings[256];
        (void)sec_audit_cipher_str(a, ciphers, sizeof ciphers);
        (void)sec_audit_akm_str(a, akms, sizeof akms);
        (void)snprintf(line, sizeof line, "security=%s", sec_audit_security_str(a));
        draw_wrapped(s, x, &y, line, AKN_THEME_ACCENT, w);
        (void)snprintf(line, sizeof line, "cipher=%s akm=%s", ciphers, akms);
        draw_wrapped(s, x, &y, line, AKN_THEME_FG, w);
        (void)snprintf(line, sizeof line, "pmf=%s wps=%s open=%u wep=%u",
                       sec_audit_pmf_str(a), sec_audit_wps_str(a), a->open ? 1u : 0u,
                       a->wep ? 1u : 0u);
        draw_wrapped(s, x, &y, line, AKN_THEME_FG, w);
        size_t n = sec_audit_findings(a, findings, sizeof findings);
        if (n == 0u) {
            (void)snprintf(findings, sizeof findings, "none observed");
        }
        draw_wrapped(s, x, &y, "findings:", AKN_THEME_FG, w);
        draw_wrapped(s, x, &y, findings, AKN_THEME_FG, w);
    } else {
        draw_wrapped(s, x, &y, "no beacon audit observed", AKN_THEME_DISABLED, w);
    }
}

static bool ap_detail_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    return e->key.key != AKN_KEY_BACK; /* BACK pops */
}

static void show_ap(size_t index)
{
    const wifi_ap_t *ap = survey_ap_at(&s_survey, index);
    if (ap == NULL) {
        return;
    }
    const uint8_t *b = ap->bssid;
    const wifi_capture_rec_t *r = capture_latest(&s_capture, b);
    uint8_t ch = ap->channel != 0u ? ap->channel : (r != NULL ? r->channel : 0u);
    int rssi = ap->frames > 0u ? (int)ap->rssi_last : (r != NULL ? (int)r->rssi : 0);

    if (r != NULL) {
        AKN_LOGI("wifi", "detail ap %u ch=%u t=%u/%u rssi=%d seq=%u", (unsigned)(index + 1u),
                   ch, r->type, r->subtype, rssi, r->seq);
    } else {
        AKN_LOGI("wifi", "detail ap %u none", (unsigned)(index + 1u));
    }
    if (ap->sec_valid) {
        const sec_audit_t *a = &ap->sec;
        char ciphers[64];
        char akms[96];
        char findings[128];
        (void)sec_audit_cipher_str(a, ciphers, sizeof ciphers);
        (void)sec_audit_akm_str(a, akms, sizeof akms);
        size_t n = sec_audit_findings(a, findings, sizeof findings);
        (void)n;
        AKN_LOGI("wifi", "audit ap %u security=%s cipher=%s akm=%s pmf=%s wps=%s open=%u wep=%u findings=%u",
                   (unsigned)(index + 1u), sec_audit_security_str(a), ciphers, akms,
                   sec_audit_pmf_str(a), sec_audit_wps_str(a), a->open ? 1u : 0u,
                   a->wep ? 1u : 0u, (unsigned)n);
    }
    s_ap_detail.index = index;
    (void)snprintf(s_ap_detail.title, sizeof s_ap_detail.title, "AP %u",
                   (unsigned)(index + 1u));
    s_ap_detail.screen = (akn_screen_t){.name = s_ap_detail.title,
                                        .on_event = ap_detail_event,
                                        .on_render = ap_detail_render,
                                        .state = &s_ap_detail};
    (void)akn_ui_push(&s_ap_detail.screen);
}

/* ---- the AP list screen --------------------------------------------------------------- */

static size_t ap_rows_visible(void)
{
    gfx_rect_t c = akn_ui_content_rect();
    return (size_t)(c.h / AP_ROW_H);
}

static bool ap_list_overflows(void)
{
    return survey_ap_count(&s_survey) > ap_rows_visible();
}

static int16_t ap_list_cols(bool overflow)
{
    gfx_rect_t c = akn_ui_content_rect();
    int16_t w = (int16_t)(c.w - 2 * AKN_THEME_TEXT_X - (overflow ? AKN_THEME_SCROLLBAR_W : 0));
    return (int16_t)(w / gfx_font_mono10.w);
}

static void fit_ascii(char *s, int16_t cols)
{
    if (cols < 0 || strlen(s) <= (size_t)cols) {
        return;
    }
    s[cols] = '\0';
}

static void ap_list_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    size_t n = survey_ap_count(&s_survey);
    bool overflow = ap_list_overflows();
    int16_t cols = ap_list_cols(overflow);
    size_t rows = ap_rows_visible();
    for (size_t i = 0; i < rows && s_ap_sel.top + i < n; i++) {
        size_t idx = s_ap_sel.top + i;
        const wifi_ap_t *ap = survey_ap_at(&s_survey, idx);
        if (ap == NULL) {
            break;
        }
        bool selected = idx == s_ap_sel.selected;
        uint16_t bg = selected ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        uint16_t fg = selected ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        int16_t y = (int16_t)(c.y + (int16_t)i * AP_ROW_H);
        if (selected) {
            gfx_fill(s, (gfx_rect_t){c.x, y, (int16_t)(c.w - (overflow ? AKN_THEME_SCROLLBAR_W : 0)),
                                     AP_ROW_H},
                     bg);
        }
        int16_t tx = (int16_t)(c.x + AKN_THEME_TEXT_X);
        char line[96];
        char ssid[WIFI_AP_SSID_MAX + 1u];
        ap_ssid_text(ap, ssid, sizeof ssid);
        char suffix[32];
        (void)snprintf(suffix, sizeof suffix, " ch=%u rssi=%d", (unsigned)ap->channel,
                       (int)ap->rssi_last);
        int16_t ssid_cols = (int16_t)(cols - (int16_t)strlen(suffix));
        if (ssid_cols < 1) {
            ssid_cols = 1;
        }
        fit_ascii(ssid, ssid_cols);
        (void)snprintf(line, sizeof line, "%s%s", ssid, suffix);
        fit_ascii(line, cols);
        (void)gfx_text(s, &gfx_font_mono10, tx, y, line, fg, bg, true);

        (void)snprintf(line, sizeof line, "%02x:%02x:%02x:%02x:%02x:%02x 2.4GHz %s",
                       ap->bssid[0], ap->bssid[1], ap->bssid[2], ap->bssid[3], ap->bssid[4],
                       ap->bssid[5], wifi_phy_str((wifi_phy_t)ap->phy));
        fit_ascii(line, cols);
        (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 10), line, fg, bg, true);

        (void)snprintf(line, sizeof line, "first=%llus last=%llus",
                       (unsigned long long)(ap->first_seen_us / 1000000ull),
                       (unsigned long long)(ap->last_seen_us / 1000000ull));
        fit_ascii(line, cols);
        (void)gfx_text(s, &gfx_font_mono10, tx, (int16_t)(y + 20), line, fg, bg, true);
    }
    if (overflow) {
        gfx_rect_t track = {(int16_t)(c.x + c.w - AKN_THEME_SCROLLBAR_W), c.y, AKN_THEME_SCROLLBAR_W,
                            c.h};
        gfx_fill(s, track, AKN_THEME_SCROLL_BAR);
        int32_t thumb_h = (int32_t)c.h * (int32_t)rows / (int32_t)n;
        int32_t thumb_y = (int32_t)c.h * (int32_t)s_ap_sel.top / (int32_t)n;
        gfx_fill(s,
                 (gfx_rect_t){track.x, (int16_t)(c.y + thumb_y), AKN_THEME_SCROLLBAR_W,
                              (int16_t)(thumb_h < 4 ? 4 : thumb_h)},
                 AKN_THEME_SCROLL_THUMB);
    }
}

static void ap_list_select(size_t want)
{
    size_t n = survey_ap_count(&s_survey);
    if (n == 0u) {
        return;
    }
    if (want >= n) {
        want = n - 1u;
    }
    s_ap_sel.selected = want;
    size_t rows = ap_rows_visible();
    if (s_ap_sel.selected < s_ap_sel.top) {
        s_ap_sel.top = s_ap_sel.selected;
    } else if (s_ap_sel.selected >= s_ap_sel.top + rows) {
        s_ap_sel.top = s_ap_sel.selected + 1u - rows;
    }
    akn_ui_invalidate(&s_ap_sel.screen, akn_ui_content_rect());
    /* Numbered labels only: an identifier never reaches the console. */
    AKN_LOGI("menu", "sel=%u \"AP %u\"", (unsigned)s_ap_sel.selected,
               (unsigned)(s_ap_sel.selected + 1u));
    akn_buzzer_click();
}

static bool ap_list_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    bool press_or_repeat = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    switch ((akn_key_t)e->key.key) {
        case AKN_KEY_UP:
        case AKN_KEY_DOWN: {
            if (!press_or_repeat) {
                return true;
            }
            size_t n = survey_ap_count(&s_survey);
            if (n == 0u) {
                return true;
            }
            size_t sel = s_ap_sel.selected;
            if (e->key.key == AKN_KEY_UP) {
                sel = (sel == 0u) ? n - 1u : sel - 1u;
            } else {
                sel = (sel + 1u) % n;
            }
            ap_list_select(sel);
            return true;
        }
        case AKN_KEY_OK:
            if (e->key.action != AKN_KEY_SHORT) {
                return true;
            }
            if (survey_ap_count(&s_survey) == 0u) {
                akn_buzzer_reject();
            } else {
                show_ap(s_ap_sel.selected);
            }
            return true;
        case AKN_KEY_LEFT:
        case AKN_KEY_RIGHT:
            return true;
        case AKN_KEY_BACK:
            return false; /* akn_ui pops */
    }
    return true;
}

static void open_ap_list(void)
{
    refresh();
    akn_wifi_capture_copy(&s_capture);
    size_t n = survey_ap_count(&s_survey);
    AKN_LOGI("wifi", "list aps n=%u", (unsigned)n);
    if (n == 0u) {
        alert("APs", "Nothing seen yet.");
        return;
    }
    s_ap_sel.selected = 0;
    s_ap_sel.top = 0;
    s_ap_sel.screen = (akn_screen_t){.name = "Access points",
                                     .on_event = ap_list_event,
                                     .on_render = ap_list_render,
                                     .state = &s_ap_sel};
    (void)akn_ui_push(&s_ap_sel.screen);
}

/* ---- the history graph screen (AKN-0004/0005) ------------------------------------------ */

static void history_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    uint32_t n = wifi_history_len(&s_history);
    char hdr[64];
    (void)snprintf(hdr, sizeof hdr, "History n=%lu ch=%u", (unsigned long)n,
                   (unsigned)wifi_history_channel(&s_history));
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(c.y + 4), hdr, AKN_THEME_FG,
                   AKN_THEME_BG, true);
    if (n == 0u) {
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(c.y + 24),
                       "No history yet", AKN_THEME_DISABLED, AKN_THEME_BG, true);
        return;
    }
    int16_t gx = AKN_THEME_TEXT_X;
    int16_t gw = (int16_t)(c.w - 2 * AKN_THEME_TEXT_X);
    int16_t gy = (int16_t)(c.y + 22);
    int16_t gh = 132;
    /* grid lines at -80, -60, -40 dBm */
    for (int16_t k = 1; k <= 3; k++) {
        gfx_hline(s, gx, (int16_t)(gy + gh * k / 4), gw, AKN_THEME_SCROLL_BAR);
    }
    gfx_hline(s, gx, (int16_t)(gy + gh), gw, AKN_THEME_FG);
    int16_t ring_n = (int16_t)WIFI_HISTORY_RING;
    int16_t slot = (int16_t)(gw / ring_n);
    for (uint32_t i = 0; i < WIFI_HISTORY_RING; i++) {
        int16_t x = (int16_t)(gx + (int16_t)i * slot);
        const wifi_history_entry_t *e =
            (i < n) ? wifi_history_at(&s_history, i) : NULL;
        if (e == NULL || e->frames == 0u) {
            gfx_fill(s, (gfx_rect_t){x, (int16_t)(gy + gh - 1), (int16_t)(slot - 1), 1},
                     AKN_THEME_DISABLED);
            continue;
        }
        int rssi = e->rssi_last;
        if (rssi < -100) {
            rssi = -100;
        }
        if (rssi > -20) {
            rssi = -20;
        }
        int16_t bh = (int16_t)(4 + (rssi + 100) * (gh - 4) / 80);
        uint16_t colour = (e->channel % 2u) != 0u ? AKN_THEME_ACCENT : AKN_THEME_ACTIVE;
        gfx_fill(s, (gfx_rect_t){x, (int16_t)(gy + gh - bh), (int16_t)(slot - 1), bh}, colour);
    }
    char foot[64];
    const wifi_history_entry_t *oldest = wifi_history_at(&s_history, 0u);
    const wifi_history_entry_t *newest = wifi_history_at(&s_history, n - 1u);
    (void)snprintf(foot, sizeof foot, "old ch%u new ch%u dwell %lums",
                   oldest != NULL ? (unsigned)oldest->channel : 0u,
                   newest != NULL ? (unsigned)newest->channel : 0u,
                   (unsigned long)(s_history.dwell_us / 1000u));
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(gy + gh + 4), foot,
                   AKN_THEME_FG, AKN_THEME_BG, true);
}

static bool history_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    return e->key.key != AKN_KEY_BACK; /* BACK pops */
}

static void open_history(void)
{
    akn_wifi_history_copy(&s_history);
    AKN_LOGI("wifi", "history n=%lu ch=%u", (unsigned long)wifi_history_len(&s_history),
               (unsigned)wifi_history_channel(&s_history));
    s_history_screen = (akn_screen_t){.name = "History",
                                      .on_event = history_event,
                                      .on_render = history_render,
                                      .state = NULL};
    (void)akn_ui_push(&s_history_screen);
}

/* ---- the BLE device list and its detail view ------------------------------------------- */

static size_t list_count(void)
{
    return s_ble.count < BLE_SVC_MAX_DEVICES ? s_ble.count : BLE_SVC_MAX_DEVICES;
}

static const char *list_value(size_t index, void *ctx)
{
    (void)ctx;
    (void)snprintf(s_list_val, sizeof s_list_val, "%d", s_ble.dev[index].rssi_last);
    return s_list_val;
}

static void show_device(size_t index)
{
    const ble_device_t *d = &s_ble.dev[index];
    char name[BLE_SVC_NAME_MAX + 1u];
    char addr[BLE_SVC_ADDR_STR];
    char msg[128];
    ble_svc_name_str(d, name, sizeof name);
    ble_svc_addr_str(d->addr, addr, sizeof addr);
    AKN_LOGI("wifi", "detail dev %u type=%u rssi=%d name_len=%u", (unsigned)(index + 1u),
               d->addr_type, d->rssi_last, d->name_len);
    (void)snprintf(msg, sizeof msg, "%s  type %u  RSSI %d dBm  name %s", addr, d->addr_type,
                   d->rssi_last, name);
    alert(s_list_label[index], msg);
}

static void list_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index >= list_count()) {
        return;
    }
    show_device(index);
}

/* Events reach the top screen: the save's completion is handled wherever it lands. */
static bool list_event(akn_screen_t *self, const akn_event_t *e)
{
    wifiapp_saved_t r;
    if (wifiapp_save_event(e, &r)) {
        save_done(&r);
        return true;
    }
    return s_list_event(self, e);
}

static void open_list(list_kind_t kind)
{
    if (kind == LIST_APS) {
        open_ap_list();
        return;
    }
    s_list_kind = kind;
    refresh();
    akn_wifi_capture_copy(&s_capture);
    size_t n = list_count();
    AKN_LOGI("wifi", "list %s n=%u", kind == LIST_APS ? "aps" : "devices", (unsigned)n);
    if (n == 0u) {
        alert("Devices", "Nothing seen yet.");
        return;
    }
    for (size_t i = 0; i < n; i++) {
        /* Numbered labels: the menu logs a label on every move, and an identifier
         * never reaches the console (SECURITY_SCOPE §2); the detail shows it. */
        (void)snprintf(s_list_label[i], sizeof s_list_label[i], "Device %u", (unsigned)(i + 1u));
        s_list_items[i] = (ui_menu_item_t){.label = s_list_label[i]};
    }
    ui_menu_init(&s_list, "BLE devices", s_list_items, n, list_activate, NULL);
    s_list.value = list_value;
    s_list_event = s_list.screen.on_event;
    s_list.screen.on_event = list_event;
    (void)akn_ui_push(&s_list.screen);
}

/* ---- home --------------------------------------------------------------------------------- */

static void home_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index == ROW_APS) {
        open_list(LIST_APS);
    } else if (index == ROW_DEVICES) {
        open_list(LIST_DEVICES);
    } else if (index == ROW_SAVE) {
        save_ask();
    } else if (index == ROW_HISTORY) {
        open_history();
    }
}

static bool wifi_event(akn_screen_t *self, const akn_event_t *e)
{
    wifiapp_saved_t r;
    if (wifiapp_save_event(e, &r)) {
        save_done(&r);
        return true;
    }
    /* Refresh once a second on the diagnostics sample (as the Diagnostics app does)
     * and at once when a radio comes up or goes down. */
    if (e->type == AKN_EVT_SYSTEM &&
        (e->system.id == AKN_SYS_DIAG_SAMPLE || e->system.id == AKN_SYS_WIFI ||
         e->system.id == AKN_SYS_BLE)) {
        refresh();
    }
    return s_menu_event(self, e);
}

static akn_err_t wifi_on_start(void **state)
{
    (void)state;
    s_last_log[0] = '\0';
    memset(&s_survey, 0, sizeof s_survey);
    memset(&s_ble, 0, sizeof s_ble);
    memset(&s_history, 0, sizeof s_history);
    wifiapp_save_reset();
    akn_diag_log_memory("wifi-open");
    /* A radio that does not come up is shown "off" (the service logs why and
     * publishes the module event); the other one still runs. */
    (void)akn_wifi_start();
    (void)akn_ble_start();
    akn_diag_log_memory("wifi-start");

    ui_menu_init(&s_menu, "WiFi: Survey", k_items, ROW_COUNT, home_activate, NULL);
    s_menu.value = value_of;
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = wifi_event;
    refresh();
    return AKN_OK;
}

/* The manager has joined the worker before this runs: a save cannot outlive the app. */
static void wifi_on_stop(void *state)
{
    (void)state;
    akn_diag_log_memory("wifi-scan"); /* the radios are still scanning */
    akn_wifi_stop();
    akn_ble_stop();
    wifiapp_save_reset();
    akn_diag_log_memory("wifi-stop");
    AKN_LOGI("wifi", "scan stopped");
}

static akn_screen_t *wifi_screen(void *state)
{
    (void)state;
    return &s_menu.screen;
}

const akn_app_t app_wifi = {
    .id = "wifi",
    .title = "WiFi: Survey",
    .category = "WiFi",
    .on_start = wifi_on_start,
    .on_stop = wifi_on_stop,
    .screen = wifi_screen,
    .caps_required = 0, /* always available on the ESP32-S3 (ADR-0030) */
};
