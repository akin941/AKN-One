/*
 * app_settings.c — Settings (TASKS.md AKN-0205, AKN-0018): brightness,
 * volume, key repeat, log level and screen off (LEFT/RIGHT or OK steps and
 * applies at once), read-only storage medium/space and log-ring rows, then
 * Restore defaults and Factory reset (double-confirmed: deletes every file
 * in the five storage directories and restores all settings). Leaving the
 * app commits the changes to NVS, so a value survives a reboot.
 */
#include <stdio.h>
#include <string.h>
#include "akn_app.h"
#include "akn_log.h"
#include "akn_settings.h"
#include "akn_storage.h"
#include "akn_storage_medium.h"
#include "ui_dialog.h"
#include "ui_menu.h"

enum {
    ROW_RESTORE = AKN_SET_COUNT,
    ROW_STORAGE,
    ROW_LOGS,
    ROW_FACTORY,
    ROW_COUNT
};

#define NOTE_RESET_DONE 400

static const ui_menu_item_t k_items[ROW_COUNT] = {
    [AKN_SET_BRIGHTNESS] = {.label = "Brightness"},
    [AKN_SET_VOLUME] = {.label = "Volume"},
    [AKN_SET_REPEAT] = {.label = "Key repeat"},
    [AKN_SET_LOG_LEVEL] = {.label = "Log level"},
    [AKN_SET_SCREEN_OFF] = {.label = "Screen off"},
    [ROW_RESTORE] = {.label = "Restore defaults"},
    [ROW_STORAGE] = {.label = "Storage", .disabled = true},
    [ROW_LOGS] = {.label = "Log ring", .disabled = true},
    [ROW_FACTORY] = {.label = "Factory reset"},
};
static ui_menu_t s_menu;
static bool (*s_menu_event)(akn_screen_t *self, const akn_event_t *e);
static char s_value[24];
static char s_storage[24];
static char s_logs[16];
static bool s_resetting;
static size_t s_reset_files;
static akn_err_t s_reset_err;

static void storage_text(char *out, size_t n)
{
    akn_storage_state_t st = akn_storage_state();
    if (st == AKN_STORAGE_MOUNTED) {
        akn_medium_space_t sp;
        const char *medium = akn_storage_medium_name();
        const char *name = strcmp(medium, "flash-fat") == 0 ? "internal"
                           : strcmp(medium, "sdspi") == 0  ? "SD"
                                                           : medium;
        if (akn_storage_space(&sp) == AKN_OK && sp.total_bytes > 0u) {
            uint32_t free_mb = (uint32_t)(sp.free_bytes >> 20);
            uint32_t total_mb = (uint32_t)(sp.total_bytes >> 20);
            (void)snprintf(out, n, "%s %u/%u MB", name, (unsigned)free_mb,
                           (unsigned)total_mb);
        } else {
            (void)snprintf(out, n, "%s mounted", name);
        }
    } else if (st == AKN_STORAGE_EXPORTED) {
        (void)snprintf(out, n, "USB exported");
    } else {
        (void)snprintf(out, n, "%s", akn_storage_state_str(st));
    }
}

static void logs_text(char *out, size_t n)
{
    akn_log_ring_info_t info;
    akn_log_ring_info(&info);
    if (info.capacity == 0u) {
        (void)snprintf(out, n, "off");
    } else {
        (void)snprintf(out, n, "%lu lines", (unsigned long)info.lines);
    }
}

static const char *value_of(size_t index, void *ctx)
{
    (void)ctx;
    if (index == ROW_STORAGE) {
        storage_text(s_storage, sizeof s_storage);
        return s_storage;
    }
    if (index == ROW_LOGS) {
        logs_text(s_logs, sizeof s_logs);
        return s_logs;
    }
    if (index >= AKN_SET_COUNT) {
        return NULL;
    }
    const akn_setting_desc_t *d = akn_settings_desc((akn_setting_t)index);
    uint8_t v = akn_settings_get((akn_setting_t)index);
    if (d->labels != NULL) {
        return d->labels[v - d->min];
    }
    (void)snprintf(s_value, sizeof s_value, "%u%%", (unsigned)v);
    return s_value;
}

/* One step in dir, clamped (wrap: past the end goes back to the start). */
static bool step(size_t index, int dir, bool wrap)
{
    if (index >= AKN_SET_COUNT) {
        return false;
    }
    akn_setting_t key = (akn_setting_t)index;
    const akn_setting_desc_t *d = akn_settings_desc(key);
    int v = (int)akn_settings_get(key) + dir * (int)d->step;
    if (v > (int)d->max) {
        v = wrap ? (int)d->min : (int)d->max;
    } else if (v < (int)d->min) {
        v = (int)d->min;
    }
    uint8_t old = akn_settings_get(key);
    return akn_settings_set(key, (uint8_t)v) == AKN_OK && old != (uint8_t)v;
}

static bool adjust(size_t index, int dir, void *ctx)
{
    (void)ctx;
    return step(index, dir, false);
}

static void restore_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result == AKN_DIALOG_OK) {
        (void)akn_settings_restore_defaults();
        akn_ui_invalidate(&s_menu.screen, akn_ui_content_rect());
    }
}

/* ---- factory reset (worker wipes files, UI restores settings) ---------------------------- */

typedef struct {
    char names[16][33];
    size_t count;
} wipe_batch_t;

static bool wipe_collect(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    wipe_batch_t *b = ctx;
    if (b->count >= 16u) {
        return false;
    }
    (void)snprintf(b->names[b->count], sizeof b->names[0], "%s", name);
    b->count++;
    return b->count < 16u;
}

static void reset_worker(void *ctx)
{
    (void)ctx;
    s_reset_files = 0u;
    s_reset_err = AKN_OK;
    if (akn_storage_state() != AKN_STORAGE_MOUNTED) {
        s_reset_err = akn_storage_state() == AKN_STORAGE_EXPORTED ? AKN_ERR_BUSY : AKN_ERR_STATE;
        AKN_LOGW("settings", "factory reset: files skipped (%s)",
                 akn_storage_state() == AKN_STORAGE_EXPORTED ? "storage exported over USB"
                                                             : "storage unavailable");
    } else {
        for (int d = AKN_DIR_CAPTURES; d <= AKN_DIR_SCRIPTS && s_reset_err == AKN_OK; d++) {
            for (int pass = 0; pass < 64 && s_reset_err == AKN_OK; pass++) {
                wipe_batch_t b;
                b.count = 0u;
                s_reset_err = akn_storage_list((akn_dir_t)d, wipe_collect, &b);
                if (s_reset_err != AKN_OK || b.count == 0u) {
                    break;
                }
                for (size_t i = 0; i < b.count; i++) {
                    s_reset_err = akn_storage_remove((akn_dir_t)d, b.names[i]);
                    if (s_reset_err != AKN_OK) {
                        break;
                    }
                    s_reset_files++;
                }
            }
        }
    }
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_NOTIFY;
    e.app.arg = NOTE_RESET_DONE;
    (void)akn_event_publish(&e);
}

static void factory_second_done(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("settings", "factory reset cancelled");
        return;
    }
    if (akn_app_worker_start(reset_worker, NULL) != AKN_OK) {
        AKN_LOGW("settings", "factory reset not started");
        (void)akn_ui_dialog_alert("Factory reset", "busy", NULL, NULL);
        return;
    }
    s_resetting = true;
    AKN_LOGI("settings", "factory reset start");
}

static void factory_first_done(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("settings", "factory reset cancelled");
        return;
    }
    (void)akn_ui_dialog_confirm("Confirm erase?",
                                  "This cannot be undone. Delete all files and restore every "
                                  "setting to its default?",
                                  factory_second_done, NULL);
}

static void factory_start(void)
{
    if (s_resetting) {
        return;
    }
    (void)akn_ui_dialog_confirm("Factory reset?",
                                  "Delete ALL files in captures, logs, apps, config and scripts "
                                  "and restore all settings?",
                                  factory_first_done, NULL);
}

/* ---- events ------------------------------------------------------------------------------ */

static bool settings_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type == AKN_EVT_APP_REQUEST && e->app.id == AKN_APP_REQ_NOTIFY &&
        e->app.arg == NOTE_RESET_DONE) {
        s_resetting = false;
        akn_err_t serr = akn_settings_restore_defaults();
        if (serr != AKN_OK || s_reset_err != AKN_OK) {
            char msg[64];
            if (s_reset_err == AKN_ERR_BUSY) {
                (void)snprintf(msg, sizeof msg, "settings restored; storage exported, files kept");
            } else if (s_reset_err == AKN_ERR_STATE) {
                (void)snprintf(msg, sizeof msg, "settings restored; storage unavailable");
            } else if (s_reset_err != AKN_OK) {
                (void)snprintf(msg, sizeof msg, "files: %s", akn_err_str(s_reset_err));
            } else {
                (void)snprintf(msg, sizeof msg, "settings: %s", akn_err_str(serr));
            }
            AKN_LOGW("settings", "factory reset done files=%u storage=%s settings=%s",
                     (unsigned)s_reset_files,
                     s_reset_err == AKN_OK
                         ? "cleared"
                         : (s_reset_err == AKN_ERR_BUSY ? "exported" : "unavailable"),
                     serr == AKN_OK ? "ok" : "failed");
            (void)akn_ui_dialog_alert("Factory reset", msg, NULL, NULL);
        } else {
            AKN_LOGI("settings", "factory reset done files=%u storage=cleared settings=ok",
                     (unsigned)s_reset_files);
            (void)akn_ui_dialog_alert("Factory reset", "All files deleted; settings restored.",
                                      NULL, NULL);
        }
        akn_ui_invalidate(self, akn_ui_content_rect());
        return true;
    }
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_STORAGE) {
        akn_ui_invalidate(self, akn_ui_content_rect());
        return true;
    }
    return s_menu_event(self, e);
}

static void activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index == ROW_RESTORE) {
        (void)akn_ui_dialog_confirm("Restore defaults?",
                                      "Every setting goes back to its default.", restore_confirmed,
                                      NULL);
    } else if (index == ROW_FACTORY) {
        factory_start();
    } else if (index < AKN_SET_COUNT && step(index, +1, true)) {
        akn_ui_invalidate(&s_menu.screen, akn_ui_content_rect());
    }
}

static akn_screen_t *settings_screen(void *state)
{
    (void)state;
    s_resetting = false;
    ui_menu_init(&s_menu, "Settings", k_items, ROW_COUNT, activate, NULL);
    s_menu.value = value_of;
    s_menu.adjust = adjust;
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = settings_event;
    return &s_menu.screen;
}

/* BACK, long-BACK or a fault: what changed is written now. */
static void settings_stop(void *state)
{
    (void)state;
    (void)akn_settings_commit();
}

/* Launcher icon (16x16, 1bpp — ui_menu.h): three sliders. */
static const uint8_t k_icon[32] = {
    0x00, 0x00, 0x18, 0x00, 0xFF, 0xFF, 0x18, 0x00, 0x00, 0x00, 0x00, 0xC0, 0xFF, 0xFF, 0x00, 0xC0,
    0x00, 0x00, 0x00, 0x06, 0xFF, 0xFF, 0x00, 0x06, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const akn_app_t app_settings = {
    .id = "settings",
    .title = "Settings",
    .category = "System",
    .on_stop = settings_stop,
    .screen = settings_screen,
    .icon = k_icon,
};
