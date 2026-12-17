/*
 * storage_ui.c — storage state → status bar and alert (storage_ui.h).
 * Runs on the UI task: it is the event bus's one consumer.
 */
#include "storage_ui.h"
#include "akn_event.h"
#include "akn_storage.h"
#include "akn_ui.h"
#include "ui_dialog.h"

static akn_storage_state_t s_last = AKN_STORAGE_NOT_FITTED;

static akn_ui_storage_icon_t icon_for(akn_storage_state_t state)
{
    switch (state) {
        case AKN_STORAGE_NOT_FITTED:
            return AKN_UI_STORAGE_NONE;
        case AKN_STORAGE_ABSENT:
            return AKN_UI_STORAGE_ABSENT;
        case AKN_STORAGE_MOUNTED:
        case AKN_STORAGE_EXPORTED:
            return AKN_UI_STORAGE_MOUNTED;
        case AKN_STORAGE_UNUSABLE:
        case AKN_STORAGE_REMOVED:
            return AKN_UI_STORAGE_ERROR;
        case AKN_STORAGE_EJECTED:
            return AKN_UI_STORAGE_EJECTED;
    }
    return AKN_UI_STORAGE_NONE;
}

static void on_storage(const akn_event_t *e, void *ctx)
{
    (void)ctx;
    if (e->system.id != AKN_SYS_STORAGE) {
        return;
    }
    akn_storage_state_t state = (akn_storage_state_t)e->system.arg;
    akn_ui_status_set_storage(icon_for(state));
    /* Only an unexpected loss is announced; an eject was the user's own act.
     * If another dialog is open the glyph alone tells (the alert is BUSY). */
    if (s_last == AKN_STORAGE_MOUNTED && state == AKN_STORAGE_REMOVED) {
        (void)akn_ui_dialog_alert("SD card removed", "Data being written may be incomplete.",
                                    NULL, NULL);
    }
    s_last = state;
}

akn_err_t storage_ui_init(void)
{
    return akn_event_subscribe(AKN_EVT_MASK(AKN_EVT_SYSTEM), on_storage, NULL);
}
