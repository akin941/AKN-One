/*
 * app_apptest.c — App Test (TASKS.md AKN-0105, AKN-0108): a list of
 * platform services to exercise. `Confirm dialog` asks, and on OK opens a
 * `Done` alert from the confirm's `done` (a dialog opened from a dialog's
 * result); `Alert dialog` shows an alert; the worker and fault items are in
 * app_apptest_worker.c. Every outcome is logged for the scenarios.
 */
#include <stdio.h>
#include "apptest.h"
#include "akn_app.h"
#include "akn_log.h"
#include "ui_dialog.h"
#include "ui_menu.h"

static char s_worker_label[24] = "Worker demo";

static const ui_menu_item_t k_items[] = {
    {.label = "Confirm dialog"}, {.label = "Alert dialog"},     {.label = s_worker_label},
    {.label = "Fail"},           {.label = "Fail from worker"}, {.label = "Worker ignores stop"},
    {.label = "IR self-test"},
};

static ui_menu_t s_menu;
static bool (*s_menu_event)(akn_screen_t *self, const akn_event_t *e);

static void alert_closed(akn_dialog_result_t result, void *ctx)
{
    (void)result;
    AKN_LOGI("apptest", "%s", (const char *)ctx);
}

static void confirm_done(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result == AKN_DIALOG_OK) {
        AKN_LOGI("apptest", "confirmed");
        (void)akn_ui_dialog_alert("Done", "Confirmed.", alert_closed, "done closed");
    } else {
        AKN_LOGI("apptest", "cancelled");
    }
}

static void activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index == 0) {
        /* A stack buffer on purpose: the dialog copies what it shows. */
        char message[64];
        (void)snprintf(message, sizeof message, "Run the confirmed action? (%s)", "App Test");
        (void)akn_ui_dialog_confirm("Confirm", message, confirm_done, NULL);
    } else if (index == 1) {
        (void)akn_ui_dialog_alert("Alert", "This is an alert. OK or BACK closes it.",
                                    alert_closed, "alert closed");
    } else if (index == 6) {
        apptest_ir_self_test(); /* AKN-0304 */
    } else {
        apptest_run(index - 2); /* the worker and fault items */
    }
}

/* The worker's progress arrives as AKN_APP_REQ_NOTIFY; keys go to the menu. */
static bool apptest_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type == AKN_EVT_APP_REQUEST && e->app.id == AKN_APP_REQ_NOTIFY) {
        (void)snprintf(s_worker_label, sizeof s_worker_label, "Worker demo  n=%d", (int)e->app.arg);
        AKN_LOGI("apptest", "worker n=%d", (int)e->app.arg);
        akn_ui_invalidate(self, akn_ui_content_rect());
        return true;
    }
    return s_menu_event(self, e);
}

static akn_screen_t *apptest_screen(void *state)
{
    (void)state;
    (void)snprintf(s_worker_label, sizeof s_worker_label, "Worker demo");
    ui_menu_init(&s_menu, "App Test", k_items, sizeof k_items / sizeof k_items[0], activate, NULL);
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = apptest_event;
    return &s_menu.screen;
}

/* Launcher icon (16x16, 1bpp — ui_menu.h). */
static const uint8_t k_icon[32] = {
    0x00, 0x00, 0xFF, 0xFC, 0x80, 0x04, 0x80, 0x14, 0x80, 0x34, 0x80, 0x64, 0xA0, 0xC4, 0xB1, 0x84,
    0x9B, 0x04, 0x8E, 0x04, 0x84, 0x04, 0x80, 0x04, 0xFF, 0xFC, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const akn_app_t app_apptest = {
    .id = "apptest",
    .title = "App Test",
    .category = "Developer",
    .screen = apptest_screen,
    .icon = k_icon,
};
