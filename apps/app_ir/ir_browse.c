/*
 * ir_browse.c — the IR app's Browse mode (TASKS.md AKN-0306): saved
 * signals listed (each parsed, invalid files shown and never sent); OK loads
 * one for ir_send.c to confirm and transmit — own devices only. Card I/O
 * runs on the app worker; the UI task only shows the results.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "ir_names.h"
#include "irapp.h"
#include "akn_app.h"
#include "akn_log.h"
#include "akn_storage.h"

#define NOTE_LISTED 101
#define NOTE_LOADED 102
#define NOTE_FAILED 103

/* NOTE: the browse list (about 800 B) and the menu's items (app_ir.c) live in PSRAM, like
 * app_hid's tables: only the CPU touches them, and the internal floor keeps room for the OTA
 * adapter (ADR-0041 §4). */
static EXT_RAM_BSS_ATTR irbrowse_entry_t s_list[IRAPP_BROWSE_MAX];
static size_t s_count;
static size_t s_pick; /* the entry being loaded / sent */
static bool s_busy;   /* a list/load worker owns irapp_work until it notifies */

static void notify(int32_t what)
{
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_NOTIFY;
    e.app.arg = what;
    (void)akn_event_publish(&e);
}

static bool collect(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    (void)ctx;
    size_t n = strlen(name);
    if (n < 4 || strcmp(name + n - 3, ".ir") != 0 || s_count == IRAPP_BROWSE_MAX) {
        return s_count < IRAPP_BROWSE_MAX;
    }
    (void)snprintf(s_list[s_count++].name, sizeof s_list[0].name, "%s", name);
    return true;
}

static int browse_order(const void *a, const void *b)
{
    return ir_names_compare(((const irbrowse_entry_t *)a)->name,
                            ((const irbrowse_entry_t *)b)->name);
}

static void list_worker(void *ctx)
{
    (void)ctx;
    s_count = 0;
    if (akn_storage_list(AKN_DIR_CAPTURES, collect, NULL) == AKN_OK) {
        qsort(s_list, s_count, sizeof s_list[0], browse_order);
    }
    for (size_t i = 0; i < s_count && !akn_app_worker_should_stop(); i++) {
        irbrowse_entry_t *e = &s_list[i];
        e->valid = irapp_load(e->name, &irapp_work.signal) == AKN_OK;
        if (e->valid) {
            irapp_describe(&irapp_work.signal, e->what, sizeof e->what);
        } else {
            (void)snprintf(e->what, sizeof e->what, "(invalid)");
        }
    }
    notify(NOTE_LISTED);
}

static void load_worker(void *ctx)
{
    (void)ctx;
    notify(irapp_load(s_list[s_pick].name, &irapp_work.signal) == AKN_OK ? NOTE_LOADED
                                                                           : NOTE_FAILED);
}

void irbrowse_open(void)
{
    s_count = 0;
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGI("irapp", "browse: %s", akn_storage_state_str(state));
        irapp_show_browse(); /* an empty list says the same on screen */
        return;
    }
    s_busy = true;
    akn_err_t err = akn_app_worker_start(list_worker, NULL);
    if (err != AKN_OK) {
        s_busy = false;
        AKN_LOGW("irapp", "browse: %s", akn_err_str(err));
        irapp_show_browse();
    }
}

bool irbrowse_busy(void)
{
    return s_busy;
}

void irbrowse_stop(void)
{
    s_count = 0;
    s_busy = false;
}

void irbrowse_forget(void)
{
    s_count = 0;
}

const irbrowse_entry_t *irbrowse_entries(size_t *count)
{
    *count = s_count;
    return s_list;
}

void irbrowse_activate(size_t index)
{
    if (index >= s_count || !s_list[index].valid) {
        AKN_LOGI("irapp", "send refused: invalid file");
        return;
    }
    s_pick = index;
    s_busy = true;
    if (akn_app_worker_start(load_worker, NULL) != AKN_OK) {
        s_busy = false;
        AKN_LOGW("irapp", "send refused: busy");
    }
}

bool irbrowse_event(const akn_event_t *e)
{
    if (e->type == AKN_EVT_APP_REQUEST && e->app.id == AKN_APP_REQ_NOTIFY &&
        e->app.arg >= NOTE_LISTED && e->app.arg <= NOTE_FAILED) {
        s_busy = false;
        if (e->app.arg == NOTE_LISTED) {
            AKN_LOGI("irapp", "browse %u files", (unsigned)s_count);
            irapp_show_browse();
        } else if (e->app.arg == NOTE_LOADED) {
            irsend_confirm(s_list[s_pick].name);
        } else if (e->app.arg == NOTE_FAILED) {
            AKN_LOGW("irapp", "send refused: cannot read %s", s_list[s_pick].name);
        }
        return true;
    }
    return false;
}
