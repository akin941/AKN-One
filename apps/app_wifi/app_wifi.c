/*
 * app_wifi.c — the Wi-Fi/BLE analysis app (TASKS.md STARK-1007/1008, ADR-0027…0030,
 * ADR-0033). Receive-only survey of the onboard radios: start the Wi-Fi promiscuous
 * scan and the BLE observer on entry (lazy bring-up, ADR-0028), show the live AP /
 * frame and BLE-device counts, stop both on exit. No transmit control exists
 * (ADR-0027 §3). Always available on the ESP32-S3, not capability-gated (ADR-0030).
 *
 * Home is a value menu refreshed once a second. OK on "APs" lists the access points
 * seen (a snapshot, numbered, with their RSSI) and OK on one shows its BSSID and
 * the dissected header fields of its latest frame; OK on "Devices" does the same for the BLE
 * advertisers. "Save to card" asks first, then writes the survey to logs/wifi_NNNN.txt and reads it
 * back (wifi_files.c). Identifiers are shown on the screen and written to the user's card only —
 * the console log carries counts and header numbers, never a BSSID, an address or a name
 * (SECURITY_SCOPE §2).
 */
#include <stdio.h>
#include <string.h>

#include "ble_svc.h"
#include "stark_app.h"
#include "stark_ble.h"
#include "stark_diag.h"
#include "stark_event.h"
#include "stark_log.h"
#include "stark_storage.h"
#include "stark_ui.h"
#include "stark_wifi.h"
#include "ui_dialog.h"
#include "ui_menu.h"
#include "wifiapp.h"

enum { ROW_WIFI = 0, ROW_APS, ROW_FRAMES, ROW_BLE, ROW_DEVICES, ROW_SAVE, ROW_COUNT };

static const ui_menu_item_t k_items[ROW_COUNT] = {
    {.label = "Wi-Fi"}, {.label = "APs"},     {.label = "Frames"},
    {.label = "BLE"},   {.label = "Devices"}, {.label = "Save to card"},
};

#define LIST_MAX                                                                                   \
    (WIFI_SURVEY_MAX_BSSIDS > BLE_SVC_MAX_DEVICES ? WIFI_SURVEY_MAX_BSSIDS : BLE_SVC_MAX_DEVICES)

typedef enum { LIST_APS, LIST_DEVICES } list_kind_t;

static ui_menu_t s_menu;
static bool (*s_menu_event)(stark_screen_t *self, const stark_event_t *e);
static char s_val[ROW_COUNT][12];
static char s_last_log[64];

/* Snapshot of the survey, taken on refresh so value() never locks. */
static wifi_survey_t s_survey;
static ble_svc_t s_ble;
static bool s_wifi_up;
static bool s_ble_up;

/* The list screen: a snapshot taken when it opens (PSRAM, linker.lf; UI task only). */
static ui_menu_t s_list;
static bool (*s_list_event)(stark_screen_t *self, const stark_event_t *e);
static list_kind_t s_list_kind;
static ui_menu_item_t s_list_items[LIST_MAX];
static char s_list_label[LIST_MAX][20]; /* "AP 32", "Device 32" */
static char s_list_val[12];
static wifi_capture_t s_capture;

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
    (void)stark_ui_dialog_alert(title, text, NULL, NULL);
}

static const char *value_of(size_t index, void *ctx)
{
    (void)ctx;
    switch (index) {
        case ROW_WIFI:
            return s_wifi_up ? "scan" : "off";
        case ROW_APS:
            (void)snprintf(s_val[ROW_APS], sizeof s_val[ROW_APS], "%u", s_survey.bssid_count);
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
 * or the AP/device counts change, so the survey is observable (to the integration
 * tests) without a line per frame. The summary is aggregate counts only — never a
 * captured frame or identifier (SECURITY_SCOPE §2). */
static void refresh(void)
{
    stark_wifi_survey_copy(&s_survey);
    stark_ble_devices_copy(&s_ble);
    s_wifi_up = stark_wifi_ready();
    s_ble_up = stark_ble_ready();
    stark_ui_invalidate(&s_menu.screen, stark_ui_content_rect());

    char key[64];
    (void)snprintf(key, sizeof key, "wifi=%s aps=%u ble=%s devices=%u", s_wifi_up ? "scan" : "off",
                   s_survey.bssid_count, s_ble_up ? "scan" : "off", s_ble.count);
    if (strcmp(key, s_last_log) != 0) {
        (void)snprintf(s_last_log, sizeof s_last_log, "%s", key);
        STARK_LOGI("wifi", "survey %s frames=%lu", key, (unsigned long)wifi_frames_total());
    }
}

/* ---- the save (ADR-0033) ----------------------------------------------------------------- */

static void save_done(const wifiapp_saved_t *r)
{
    char msg[64];
    stark_diag_log_memory("wifi-save"); /* right after the card write and read-back */
    if (r->err == STARK_OK) {
        STARK_LOGI("wifi", "capture saved %s %lu B hash 0x%08lx read back match", r->name,
                   (unsigned long)r->bytes, (unsigned long)r->hash);
        (void)snprintf(msg, sizeof msg, "logs/%s", r->name);
        alert("Survey saved", msg);
    } else if (r->mismatch) {
        STARK_LOGW("wifi", "capture read-back mismatch %s", r->name);
        alert("Save failed", "The card did not read back what was written.");
    } else if (r->err == STARK_ERR_STATE) {
        STARK_LOGI("wifi", "capture refused (no card)");
        alert("No card", "Insert a card to save the survey.");
    } else {
        STARK_LOGW("wifi", "capture failed: %s", stark_err_str(r->err));
        alert("Save failed", stark_err_str(r->err));
    }
    stark_ui_invalidate(&s_menu.screen, stark_ui_content_rect());
}

static void save_confirmed(stark_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != STARK_DIALOG_OK) {
        STARK_LOGI("wifi", "capture cancelled");
        return;
    }
    stark_err_t err = wifiapp_save_start();
    if (err != STARK_OK) {
        STARK_LOGW("wifi", "capture not started: %s", stark_err_str(err));
        alert("Save failed", stark_err_str(err));
        return;
    }
    STARK_LOGI("wifi", "capture start");
    stark_ui_invalidate(&s_menu.screen, stark_ui_content_rect());
}

static void save_ask(void)
{
    stark_storage_state_t state = stark_storage_state();
    if (wifiapp_save_busy()) {
        STARK_LOGI("wifi", "capture refused (busy)");
        return;
    }
    if (state != STARK_STORAGE_MOUNTED) {
        STARK_LOGI("wifi", "capture refused (%s)", stark_storage_state_str(state));
        alert("No card", "Insert a card to save the survey.");
        return;
    }
    (void)stark_ui_dialog_confirm("Save survey", "Write the Wi-Fi/BLE survey to logs/ on the card?",
                                  save_confirmed, NULL);
}

/* ---- the lists and the detail view -------------------------------------------------------- */

static size_t list_count(void)
{
    if (s_list_kind == LIST_APS) {
        return s_survey.bssid_count < WIFI_SURVEY_MAX_BSSIDS ? s_survey.bssid_count
                                                             : WIFI_SURVEY_MAX_BSSIDS;
    }
    return s_ble.count < BLE_SVC_MAX_DEVICES ? s_ble.count : BLE_SVC_MAX_DEVICES;
}

static const char *list_value(size_t index, void *ctx)
{
    (void)ctx;
    int rssi = 0;
    if (s_list_kind == LIST_APS) {
        const wifi_capture_rec_t *r = capture_latest(&s_capture, s_survey.bssids[index]);
        if (r == NULL) {
            return "";
        }
        rssi = r->rssi;
    } else {
        rssi = s_ble.dev[index].rssi_last;
    }
    (void)snprintf(s_list_val, sizeof s_list_val, "%d", rssi);
    return s_list_val;
}

static void show_ap(size_t index)
{
    const uint8_t *b = s_survey.bssids[index];
    const wifi_capture_rec_t *r = capture_latest(&s_capture, b);
    char bssid[BLE_SVC_ADDR_STR];
    char msg[128];
    (void)snprintf(bssid, sizeof bssid, "%02x:%02x:%02x:%02x:%02x:%02x", b[0], b[1], b[2], b[3],
                   b[4], b[5]);
    if (r == NULL) {
        STARK_LOGI("wifi", "detail ap %u none", (unsigned)(index + 1u));
        (void)snprintf(msg, sizeof msg, "BSSID %s  no recent frame", bssid);
    } else {
        STARK_LOGI("wifi", "detail ap %u ch=%u t=%u/%u rssi=%d seq=%u", (unsigned)(index + 1u),
                   r->channel, r->type, r->subtype, r->rssi, r->seq);
        (void)snprintf(msg, sizeof msg, "BSSID %s  channel %u  type %u/%u  RSSI %d dBm  seq %u",
                       bssid, r->channel, r->type, r->subtype, r->rssi, r->seq);
    }
    alert(s_list_label[index], msg);
}

static void show_device(size_t index)
{
    const ble_device_t *d = &s_ble.dev[index];
    char name[BLE_SVC_NAME_MAX + 1u];
    char addr[BLE_SVC_ADDR_STR];
    char msg[128];
    ble_svc_name_str(d, name, sizeof name);
    ble_svc_addr_str(d->addr, addr, sizeof addr);
    STARK_LOGI("wifi", "detail dev %u type=%u rssi=%d name_len=%u", (unsigned)(index + 1u),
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
    if (s_list_kind == LIST_APS) {
        show_ap(index);
    } else {
        show_device(index);
    }
}

/* Events reach the top screen: the save's completion is handled wherever it lands. */
static bool list_event(stark_screen_t *self, const stark_event_t *e)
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
    s_list_kind = kind;
    refresh();
    stark_wifi_capture_copy(&s_capture);
    size_t n = list_count();
    STARK_LOGI("wifi", "list %s n=%u", kind == LIST_APS ? "aps" : "devices", (unsigned)n);
    if (n == 0u) {
        alert(kind == LIST_APS ? "APs" : "Devices", "Nothing seen yet.");
        return;
    }
    for (size_t i = 0; i < n; i++) {
        /* Numbered labels: the menu logs a label on every move, and an identifier
         * never reaches the console (SECURITY_SCOPE §2); the detail shows it. */
        (void)snprintf(s_list_label[i], sizeof s_list_label[i], "%s %u",
                       kind == LIST_APS ? "AP" : "Device", (unsigned)(i + 1u));
        s_list_items[i] = (ui_menu_item_t){.label = s_list_label[i]};
    }
    ui_menu_init(&s_list, kind == LIST_APS ? "Access points" : "BLE devices", s_list_items, n,
                 list_activate, NULL);
    s_list.value = list_value;
    s_list_event = s_list.screen.on_event;
    s_list.screen.on_event = list_event;
    (void)stark_ui_push(&s_list.screen);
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
    }
}

static bool wifi_event(stark_screen_t *self, const stark_event_t *e)
{
    wifiapp_saved_t r;
    if (wifiapp_save_event(e, &r)) {
        save_done(&r);
        return true;
    }
    /* Refresh once a second on the diagnostics sample (as the Diagnostics app does)
     * and at once when a radio comes up or goes down. */
    if (e->type == STARK_EVT_SYSTEM &&
        (e->system.id == STARK_SYS_DIAG_SAMPLE || e->system.id == STARK_SYS_WIFI ||
         e->system.id == STARK_SYS_BLE)) {
        refresh();
    }
    return s_menu_event(self, e);
}

static stark_err_t wifi_on_start(void **state)
{
    (void)state;
    s_last_log[0] = '\0';
    memset(&s_survey, 0, sizeof s_survey);
    memset(&s_ble, 0, sizeof s_ble);
    wifiapp_save_reset();
    stark_diag_log_memory("wifi-open");
    /* A radio that does not come up is shown "off" (the service logs why and
     * publishes the module event); the other one still runs. */
    (void)stark_wifi_start();
    (void)stark_ble_start();
    stark_diag_log_memory("wifi-start");

    ui_menu_init(&s_menu, "WiFi/BLE", k_items, ROW_COUNT, home_activate, NULL);
    s_menu.value = value_of;
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = wifi_event;
    refresh();
    return STARK_OK;
}

/* The manager has joined the worker before this runs: a save cannot outlive the app. */
static void wifi_on_stop(void *state)
{
    (void)state;
    stark_diag_log_memory("wifi-scan"); /* the radios are still scanning */
    stark_wifi_stop();
    stark_ble_stop();
    wifiapp_save_reset();
    stark_diag_log_memory("wifi-stop");
    STARK_LOGI("wifi", "scan stopped");
}

static stark_screen_t *wifi_screen(void *state)
{
    (void)state;
    return &s_menu.screen;
}

const stark_app_t app_wifi = {
    .id = "wifi",
    .title = "WiFi/BLE",
    .category = "Lab",
    .on_start = wifi_on_start,
    .on_stop = wifi_on_stop,
    .screen = wifi_screen,
    .caps_required = 0, /* always available on the ESP32-S3 (ADR-0030) */
};
