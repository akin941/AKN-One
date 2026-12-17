/*
 * app_storage.c — Storage (TASKS.md AKN-0202/0203): the card's state, with
 * Eject (after a confirmation), Mount and the 100 kB write test
 * (storage_wtest.c, on the app worker). Eject and Mount are requests the storage task
 * carries out; the result comes back as AKN_SYS_STORAGE and the status row
 * follows it. Every status the row shows is logged for the scenarios.
 */
#include <inttypes.h>
#include <stdio.h>
#include <string.h>
#include "gfx_font.h"
#include "akn_app.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "storage_files.h"
#include "storage_wtest.h"
#include "ui_dialog.h"
#include "ui_menu.h"

enum { ROW_STATUS, ROW_EJECT, ROW_MOUNT, ROW_WTEST, ROW_EXPORT, ROW_FILES, ROW_LOGEXPORT };

static char s_status[48];
static char s_wtest[32] = "Write test (100 kB)";
static char s_export[32] = "USB export";
static ui_menu_item_t s_items[] = {
    [ROW_STATUS] = {.label = s_status, .disabled = true},
    [ROW_EJECT] = {.label = "Eject"},
    [ROW_MOUNT] = {.label = "Mount"},
    [ROW_WTEST] = {.label = s_wtest},
    [ROW_EXPORT] = {.label = s_export},
    [ROW_FILES] = {.label = "Browse files"},
    [ROW_LOGEXPORT] = {.label = "Export log"},
};
static ui_menu_t s_menu;
static bool (*s_menu_event)(akn_screen_t *self, const akn_event_t *e);
static bool s_export_pending;
static bool s_stop_pending;

/* Status text for a state; Mounted shows the space figures the storage task
 * cached at mount (never a card access from the UI task). */
static void refresh_status(void)
{
    akn_storage_state_t state = akn_storage_state();
    akn_medium_space_t space;
    switch (state) {
        case AKN_STORAGE_MOUNTED:
            if (akn_storage_space(&space) == AKN_OK) {
                uint32_t free_mb = (uint32_t)(space.free_bytes >> 20);
                uint32_t total_mb = (uint32_t)(space.total_bytes >> 20);
                (void)snprintf(s_status, sizeof s_status,
                               "Mounted, %" PRIu32 " of %" PRIu32 " MB free", free_mb, total_mb);
                if (strlen(s_status) > (size_t)akn_ui_text_cols(gfx_font_mono16.w, true)) {
                    /* NOTE: a 32 GB card's figures do not fit a 240-px row after "Mounted, "
                     * (AKN-1602); the figures stay, and Eject says it is mounted. */
                    (void)snprintf(s_status, sizeof s_status, "%" PRIu32 " of %" PRIu32 " MB free",
                                   free_mb, total_mb);
                }
            } else {
                (void)snprintf(s_status, sizeof s_status, "Mounted");
            }
            break;
        case AKN_STORAGE_ABSENT:
            (void)snprintf(s_status, sizeof s_status, "No card");
            break;
        case AKN_STORAGE_REMOVED:
            (void)snprintf(s_status, sizeof s_status, "Card removed");
            break;
        case AKN_STORAGE_EJECTED:
            (void)snprintf(s_status, sizeof s_status, "Ejected - safe to remove");
            break;
        case AKN_STORAGE_EXPORTED:
            (void)snprintf(s_status, sizeof s_status, "USB export - PC has disk");
            break;
        case AKN_STORAGE_UNUSABLE:
            (void)snprintf(s_status, sizeof s_status, "Card not usable");
            break;
        case AKN_STORAGE_NOT_FITTED:
            (void)snprintf(s_status, sizeof s_status, "No card slot");
            break;
    }
    (void)snprintf(s_export, sizeof s_export, "%s",
                   state == AKN_STORAGE_EXPORTED ? "Stop USB export" : "USB export");
    AKN_LOGI("storageapp", "status %s", akn_storage_state_str(state));
}

static void eject_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result == AKN_DIALOG_OK) {
        AKN_LOGI("storageapp", "eject requested");
        (void)akn_storage_request_eject();
    }
}

static void activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index == ROW_EJECT) {
        if (akn_storage_state() != AKN_STORAGE_MOUNTED) {
            AKN_LOGI("storageapp", "eject: not mounted");
            return;
        }
        (void)akn_ui_dialog_confirm("Eject card?", "Unmount the card so it can be removed.",
                                      eject_confirmed, NULL);
    } else if (index == ROW_MOUNT) {
        AKN_LOGI("storageapp", "mount requested");
        (void)akn_storage_request_mount();
    } else if (index == ROW_WTEST) {
        storage_wtest_start();
    } else if (index == ROW_FILES) {
        AKN_LOGI("storageapp", "files open");
        storage_files_open();
    } else if (index == ROW_LOGEXPORT) {
        storage_log_export_start();
    } else if (index == ROW_EXPORT) {
        if (akn_storage_state() == AKN_STORAGE_EXPORTED) {
            AKN_LOGI("storageapp", "usb export stop requested");
            s_stop_pending = true;
            (void)akn_storage_request_export_stop();
        } else {
            akn_err_t err = akn_storage_request_export();
            if (err != AKN_OK) {
                AKN_LOGW("storageapp", "usb export refused: %s", akn_err_str(err));
                (void)akn_ui_dialog_alert("USB export refused", akn_err_str(err), NULL, NULL);
            } else {
                AKN_LOGI("storageapp", "usb export requested");
                s_export_pending = true;
            }
        }
    }
}

/* Result of an export request: the storage task publishes a state event
 * (EXPORTED on success, the unchanged state when refused). */
static void export_settled(akn_screen_t *self)
{
    (void)self;
    akn_storage_state_t state = akn_storage_state();
    if (s_export_pending) {
        if (state == AKN_STORAGE_EXPORTED) {
            s_export_pending = false;
            AKN_LOGI("storageapp", "usb export active");
        } else {
            akn_err_t err = akn_storage_export_result();
            if (err != AKN_OK) {
                s_export_pending = false;
                AKN_LOGW("storageapp", "usb export refused: %s", akn_err_str(err));
                (void)akn_ui_dialog_alert("USB export refused", akn_err_str(err), NULL, NULL);
            }
        }
    }
    if (s_stop_pending && state != AKN_STORAGE_EXPORTED) {
        s_stop_pending = false;
        AKN_LOGI("storageapp", "usb export stopped");
    }
}

static bool storage_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_STORAGE) {
        refresh_status();
        export_settled(self);
        akn_ui_invalidate(self, akn_ui_content_rect());
        return true;
    }
    if (e->type == AKN_EVT_APP_REQUEST && e->app.id == AKN_APP_REQ_NOTIFY) {
        if (e->app.arg >= 0 && e->app.arg <= 100) {
            (void)snprintf(s_wtest, sizeof s_wtest, "Write test  %d%%", (int)e->app.arg);
            akn_ui_invalidate(self, akn_ui_content_rect());
        } else {
            (void)storage_files_root_notify(self, e->app.arg);
        }
        return true;
    }
    return s_menu_event(self, e);
}

static akn_screen_t *storage_screen(void *state)
{
    (void)state;
    s_export_pending = false;
    s_stop_pending = false;
    refresh_status();
    (void)snprintf(s_wtest, sizeof s_wtest, "Write test (100 kB)");
    ui_menu_init(&s_menu, "Storage", s_items, sizeof s_items / sizeof s_items[0], activate, NULL);
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = storage_event;
    return &s_menu.screen;
}

/* Leaving the app never leaves the internal volume in the PC's hands. */
static void storage_stop(void *state)
{
    (void)state;
    if (akn_storage_state() == AKN_STORAGE_EXPORTED) {
        (void)akn_storage_request_export_stop();
    }
}

/* Launcher icon (16x16, 1bpp — ui_menu.h): a memory card. */
static const uint8_t k_icon[32] = {
    0x0F, 0xF0, 0x1F, 0xF8, 0x35, 0x58, 0x75, 0x58, 0xF5, 0x58, 0xFF, 0xF8, 0xFF, 0xF8, 0xFF, 0xF8,
    0xFF, 0xF8, 0xFF, 0xF8, 0xFF, 0xF8, 0xFF, 0xF8, 0xFF, 0xF8, 0xFF, 0xF8, 0x00, 0x00, 0x00, 0x00,
};

const akn_app_t app_storage = {
    .id = "storage",
    .title = "Storage",
    .category = "System",
    .screen = storage_screen,
    .on_stop = storage_stop,
    .icon = k_icon,
};
