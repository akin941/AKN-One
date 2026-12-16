/*
 * app_lf.c — the RFID/1-Wire app (TASKS.md STARK-1106, ADR-0034/0035). Read-only: reads a 125 kHz
 * tag (EM4100, HID Prox) and scans the LF module's 1-Wire bus (iButtons, DS18B20 thermometers);
 * nothing is written to a tag or a device, and nothing is emulated (SECURITY_SCOPE §3). Gated on
 * the LF module's reader bit (STARK_CAP_LF125): dimmed without the module.
 *
 * Home: "Read tag" (OK reads for up to 3 s), "Tag" (OK shows the last tag), "1-Wire scan" (OK
 * scans), "Devices" (OK lists them, OK on one shows it) and "Save to card" (asks, then writes the
 * last read and scan to logs/lf_NNNN.txt and reads it back). Reads and scans run on the app
 * worker. IDs and ROM codes are shown on the screen and written to the user's card only — the
 * console carries the tag kind, bit counts, frame counts and device counts (SECURITY_SCOPE §2).
 */
#include <stdio.h>
#include <string.h>

#include "lfapp.h"
#include "stark_app.h"
#include "stark_caps.h"
#include "stark_diag.h"
#include "stark_event.h"
#include "stark_log.h"
#include "stark_storage.h"
#include "stark_ui.h"
#include "ui_dialog.h"
#include "ui_menu.h"

enum { ROW_READ = 0, ROW_TAG, ROW_SCAN, ROW_DEVICES, ROW_SAVE, ROW_COUNT };

static const ui_menu_item_t k_items[ROW_COUNT] = {
    {.label = "Read tag"}, {.label = "Tag"},          {.label = "1-Wire scan"},
    {.label = "Devices"},  {.label = "Save to card"},
};

static ui_menu_t s_menu;
static bool (*s_menu_event)(stark_screen_t *self, const stark_event_t *e);
static char s_val[ROW_COUNT][12];
static lfapp_job_t s_running;

static ui_menu_t s_list;
static bool (*s_list_event)(stark_screen_t *self, const stark_event_t *e);
static ui_menu_item_t s_list_items[LFAPP_DEVS_MAX];
static char s_list_label[LFAPP_DEVS_MAX][12]; /* "Device 8" */
static char s_list_val[12];

static void alert(const char *title, const char *text)
{
    (void)stark_ui_dialog_alert(title, text, NULL, NULL);
}

static const char *tag_kind_str(const lf_tag_t *t)
{
    return t->kind == LF_TAG_EM4100 ? "EM4100" : t->kind == LF_TAG_HID ? "HID" : "-";
}

static const char *value_of(size_t index, void *ctx)
{
    (void)ctx;
    size_t n = 0;
    bool scanned = false;
    (void)lfapp_devs(&n, &scanned);
    switch (index) {
        case ROW_READ:
            return (lfapp_busy() && s_running == LFAPP_JOB_READ) ? "reading" : "";
        case ROW_TAG:
            return tag_kind_str(lfapp_tag());
        case ROW_SCAN:
            return (lfapp_busy() && s_running == LFAPP_JOB_SCAN) ? "scanning" : "";
        case ROW_DEVICES:
            if (!scanned) {
                return "-";
            }
            (void)snprintf(s_val[ROW_DEVICES], sizeof s_val[ROW_DEVICES], "%u", (unsigned)n);
            return s_val[ROW_DEVICES];
        case ROW_SAVE:
            return (lfapp_busy() && s_running == LFAPP_JOB_SAVE) ? "saving" : "";
        default:
            return "";
    }
}

static void repaint(void)
{
    stark_ui_invalidate(&s_menu.screen, stark_ui_content_rect());
}

/* ---- the jobs ------------------------------------------------------------------------------ */

static void start(lfapp_job_t job, const char *what)
{
    if (lfapp_busy()) {
        STARK_LOGI("lfapp", "%s refused (busy)", what);
        return;
    }
    /* NOTE: logged before the worker exists: the worker runs on the other core and its first
     * line (the carrier) would otherwise race this one (STARK-1303). */
    STARK_LOGI("lfapp", "%s start", what);
    stark_err_t err = lfapp_start(job);
    if (err != STARK_OK) {
        STARK_LOGW("lfapp", "%s not started: %s", what, stark_err_str(err));
        alert("Not started", stark_err_str(err));
        return;
    }
    s_running = job;
    repaint();
}

static void read_done(const lfapp_done_t *d)
{
    stark_diag_log_memory("lf-read");
    const lf_tag_t *t = lfapp_tag();
    if (d->err == STARK_OK && t->kind == LF_TAG_EM4100) {
        STARK_LOGI("lfapp", "tag em4100 rf/%u frames=%u", (unsigned)t->em.rate,
                   (unsigned)t->em.frames);
    } else if (d->err == STARK_OK) {
        STARK_LOGI("lfapp", "tag hid bits=%u h10301=%u frames=%u", (unsigned)t->hid.bits,
                   t->hid.h10301 ? 1u : 0u, (unsigned)t->hid.frames);
    } else {
        STARK_LOGI("lfapp", "no tag (%s)", stark_err_str(d->err));
        alert("No tag",
              d->err == STARK_ERR_NOT_FOUND ? "Nothing answered in 3 s." : stark_err_str(d->err));
    }
}

static void scan_done(const lfapp_done_t *d)
{
    stark_diag_log_memory("lf-scan");
    size_t n = 0;
    bool scanned = false;
    const lf_ow_dev_t *dev = lfapp_devs(&n, &scanned);
    unsigned thermos = 0;
    for (size_t i = 0; i < n; i++) {
        thermos += dev[i].has_temp ? 1u : 0u;
    }
    STARK_LOGI("lfapp", "scan n=%u thermometers=%u (%s)", (unsigned)n, thermos,
               stark_err_str(d->err));
    if (d->err != STARK_OK) {
        alert("1-Wire",
              d->err == STARK_ERR_STATE ? "The 1-Wire line is held low." : stark_err_str(d->err));
    } else if (n == 0u) {
        alert("1-Wire", "No device answered.");
    }
}

static void save_done(const lfapp_done_t *d)
{
    char msg[48];
    stark_diag_log_memory("lf-save");
    if (d->err == STARK_OK) {
        STARK_LOGI("lfapp", "saved %s %lu B hash 0x%08lx read back match", d->name,
                   (unsigned long)d->bytes, (unsigned long)d->hash);
        (void)snprintf(msg, sizeof msg, "logs/%s", d->name);
        alert("Saved", msg);
    } else if (d->mismatch) {
        STARK_LOGW("lfapp", "read-back mismatch %s", d->name);
        alert("Save failed", "The card did not read back what was written.");
    } else {
        STARK_LOGW("lfapp", "save failed: %s", stark_err_str(d->err));
        alert("Save failed", stark_err_str(d->err));
    }
}

static bool handle_done(const stark_event_t *e)
{
    lfapp_done_t d;
    if (!lfapp_event(e, &d)) {
        return false;
    }
    if (d.job == LFAPP_JOB_READ) {
        read_done(&d);
    } else if (d.job == LFAPP_JOB_SCAN) {
        scan_done(&d);
    } else {
        save_done(&d);
    }
    repaint();
    return true;
}

static void save_confirmed(stark_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != STARK_DIALOG_OK) {
        STARK_LOGI("lfapp", "save cancelled");
        return;
    }
    start(LFAPP_JOB_SAVE, "save");
}

static void save_ask(void)
{
    stark_storage_state_t state = stark_storage_state();
    if (lfapp_busy()) {
        STARK_LOGI("lfapp", "save refused (busy)");
        return;
    }
    if (state != STARK_STORAGE_MOUNTED) {
        STARK_LOGI("lfapp", "save refused (%s)", stark_storage_state_str(state));
        alert("No card", "Insert a card to save the read.");
        return;
    }
    (void)stark_ui_dialog_confirm("Save read", "Write the last tag and 1-Wire scan to logs/?",
                                  save_confirmed, NULL);
}

/* ---- the tag and the devices ---------------------------------------------------------------- */

static void show_tag(void)
{
    const lf_tag_t *t = lfapp_tag();
    char msg[96];
    if (t->kind == LF_TAG_EM4100) {
        STARK_LOGI("lfapp", "detail tag em4100");
        (void)snprintf(msg, sizeof msg, "EM4100  version %02X  ID %08lX  RF/%u", t->em.version,
                       (unsigned long)t->em.id, (unsigned)t->em.rate);
    } else if (t->kind == LF_TAG_HID && t->hid.h10301) {
        STARK_LOGI("lfapp", "detail tag hid 26");
        (void)snprintf(msg, sizeof msg, "HID H10301  facility %u  card %u",
                       (unsigned)t->hid.facility, (unsigned)t->hid.card);
    } else if (t->kind == LF_TAG_HID) {
        STARK_LOGI("lfapp", "detail tag hid %u", (unsigned)t->hid.bits);
        (void)snprintf(msg, sizeof msg, "HID  %u bits  %011llX", (unsigned)t->hid.bits,
                       (unsigned long long)t->hid.data);
    } else {
        STARK_LOGI("lfapp", "detail tag none");
        (void)snprintf(msg, sizeof msg, "No tag read yet.");
    }
    alert("Tag", msg);
}

static const char *list_value(size_t index, void *ctx)
{
    (void)ctx;
    size_t n = 0;
    bool scanned = false;
    const lf_ow_dev_t *d = lfapp_devs(&n, &scanned);
    if (index >= n) {
        return "";
    }
    const char *fam = ow_family_name(d[index].rom[0]);
    (void)snprintf(s_list_val, sizeof s_list_val, "%s", fam != NULL ? fam : "?");
    return s_list_val;
}

static void list_activate(size_t index, void *ctx)
{
    (void)ctx;
    size_t n = 0;
    bool scanned = false;
    const lf_ow_dev_t *d = lfapp_devs(&n, &scanned);
    if (index >= n) {
        return;
    }
    const lf_ow_dev_t *v = &d[index];
    const char *fam = ow_family_name(v->rom[0]);
    char msg[96];
    char temp[24] = "";
    if (v->has_temp) {
        int32_t c16 = v->temp.c16;
        uint32_t mag = (uint32_t)(c16 < 0 ? -c16 : c16);
        (void)snprintf(temp, sizeof temp, "  %s%lu.%04lu C", c16 < 0 ? "-" : "",
                       (unsigned long)(mag / 16u), (unsigned long)((mag % 16u) * 625u));
    }
    STARK_LOGI("lfapp", "detail dev %u family=0x%02x temp=%s", (unsigned)(index + 1u), v->rom[0],
               v->has_temp ? "yes" : (v->temp_failed ? "failed" : "no"));
    (void)snprintf(msg, sizeof msg, "%s  %02X-%02X%02X%02X%02X%02X%02X-%02X%s",
                   fam != NULL ? fam : "unknown", v->rom[0], v->rom[6], v->rom[5], v->rom[4],
                   v->rom[3], v->rom[2], v->rom[1], v->rom[7], temp);
    alert(s_list_label[index], msg);
}

static bool list_event(stark_screen_t *self, const stark_event_t *e)
{
    if (handle_done(e)) {
        return true;
    }
    return s_list_event(self, e);
}

static void open_devices(void)
{
    size_t n = 0;
    bool scanned = false;
    (void)lfapp_devs(&n, &scanned);
    STARK_LOGI("lfapp", "list devices n=%u", (unsigned)n);
    if (n == 0u) {
        alert("Devices", scanned ? "No device answered." : "Scan the bus first.");
        return;
    }
    for (size_t i = 0; i < n; i++) {
        /* Numbered labels: the menu logs a label on every move, and a ROM code never reaches
         * the console (SECURITY_SCOPE §2); the detail shows it. */
        (void)snprintf(s_list_label[i], sizeof s_list_label[i], "Device %u", (unsigned)(i + 1u));
        s_list_items[i] = (ui_menu_item_t){.label = s_list_label[i]};
    }
    ui_menu_init(&s_list, "1-Wire devices", s_list_items, n, list_activate, NULL);
    s_list.value = list_value;
    s_list_event = s_list.screen.on_event;
    s_list.screen.on_event = list_event;
    (void)stark_ui_push(&s_list.screen);
}

/* ---- home ----------------------------------------------------------------------------------- */

static void home_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index == ROW_READ) {
        start(LFAPP_JOB_READ, "read");
    } else if (index == ROW_TAG) {
        show_tag();
    } else if (index == ROW_SCAN) {
        start(LFAPP_JOB_SCAN, "scan");
    } else if (index == ROW_DEVICES) {
        open_devices();
    } else if (index == ROW_SAVE) {
        save_ask();
    }
}

static bool lf_event(stark_screen_t *self, const stark_event_t *e)
{
    if (handle_done(e)) {
        return true;
    }
    return s_menu_event(self, e);
}

static stark_err_t lf_on_start(void **state)
{
    (void)state;
    lfapp_reset();
    stark_diag_log_memory("lf-open");
    ui_menu_init(&s_menu, "RFID/1-Wire", k_items, ROW_COUNT, home_activate, NULL);
    s_menu.value = value_of;
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = lf_event;
    return STARK_OK;
}

/* The manager has joined the worker before this runs: a read cannot outlive the app, and the
 * carrier is off whenever no read runs (stark_lf). */
static void lf_on_stop(void *state)
{
    (void)state;
    lfapp_reset();
    stark_diag_log_memory("lf-stop");
    STARK_LOGI("lfapp", "closed");
}

static stark_screen_t *lf_screen(void *state)
{
    (void)state;
    return &s_menu.screen;
}

const stark_app_t app_lf = {
    .id = "lf",
    .title = "RFID/1-Wire",
    .category = "Lab",
    .on_start = lf_on_start,
    .on_stop = lf_on_stop,
    .screen = lf_screen,
    .caps_required = STARK_CAP_LF125, /* the LF module's reader, confirmed by stark_lf */
};
