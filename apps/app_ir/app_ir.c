/*
 * app_ir.c — IR (TASKS.md AKN-0015, feature 9): learn/decode/replay and the
 * `.ir` profile manager. One menu shows the learn view (ir_view.c), a
 * capture's detail/raw timings (ir_detail.c), the saved profiles
 * (ir_browse.c) or the selected profile's actions; the name editor
 * (ir_edit.c) is pushed over the menu and transmit confirmation/guarding is
 * ir_send.c. Leaving the app stops the receiver and any transmission.
 */
#include "esp_attr.h"
#include "irapp.h"
#include "akn_app.h"
#include "akn_caps.h"
#include "akn_input.h"
#include "akn_ir.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "ui_menu.h"

typedef enum { MODE_VIEW, MODE_BROWSE, MODE_FILE, MODE_DETAIL } mode_t;

static mode_t s_mode;
static ui_menu_t s_menu;
static bool (*s_menu_event)(akn_screen_t *self, const akn_event_t *e);

static const ui_menu_item_t *items_for(mode_t mode, size_t *n)
{
    switch (mode) {
        case MODE_VIEW:
            return irview_items(n);
        case MODE_BROWSE:
            return irbrowse_items(n);
        case MODE_FILE:
            return irbrowse_file_items(n);
        case MODE_DETAIL:
            return irdetail_items(n);
    }
    *n = 0;
    return NULL;
}

static const char *title_for(mode_t mode)
{
    switch (mode) {
        case MODE_VIEW:
            return "IR";
        case MODE_BROWSE:
            return "IR files";
        case MODE_FILE:
            return "IR file";
        case MODE_DETAIL:
            return "IR signal";
    }
    return "IR";
}

static const char *value_of(size_t index, void *ctx)
{
    (void)ctx;
    switch (s_mode) {
        case MODE_VIEW:
            return irview_value(index);
        case MODE_BROWSE:
            return irbrowse_value(index);
        case MODE_FILE:
            return irbrowse_file_value(index);
        case MODE_DETAIL:
            return irdetail_value(index);
    }
    return NULL;
}

static void show(mode_t mode);

static void activate(size_t index, void *ctx)
{
    (void)ctx;
    switch (s_mode) {
        case MODE_VIEW:
            irview_activate(index);
            break;
        case MODE_BROWSE:
            irbrowse_activate(index);
            break;
        case MODE_FILE:
            irbrowse_file_activate(index);
            break;
        case MODE_DETAIL:
            irdetail_activate(index);
            break;
    }
    irapp_refresh();
}

static bool ir_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type == AKN_EVT_TICK) {
        irview_tick();
        return true;
    }
    if (irsend_event(e)) {
        irapp_refresh();
        return true;
    }
    if (irbrowse_event(e)) {
        return true;
    }
    if ((s_mode == MODE_BROWSE || s_mode == MODE_FILE) && e->type == AKN_EVT_SYSTEM &&
        e->system.id == AKN_SYS_STORAGE && e->system.arg != (int32_t)AKN_STORAGE_MOUNTED) {
        if (e->system.arg == (int32_t)AKN_STORAGE_EXPORTED) {
            AKN_LOGI("irapp", "browse: storage busy: exported over USB");
            irbrowse_forget();
            irbrowse_set_status("busy: exported");
        } else {
            AKN_LOGI("irapp", "browse: card gone");
            irbrowse_forget();
        }
        show(MODE_BROWSE);
        return false; /* the status bar still wants it */
    }
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_IR &&
        e->system.arg == AKN_IR_EVT_RX) {
        irview_drain();
        if (s_mode == MODE_VIEW) {
            irapp_refresh();
        }
        return true;
    }
    if (e->type == AKN_EVT_KEY && e->key.key == AKN_KEY_BACK &&
        e->key.action == AKN_KEY_SHORT) {
        if (s_mode == MODE_BROWSE) {
            show(MODE_VIEW); /* BACK leaves the list, not the app */
            return true;
        }
        if (s_mode == MODE_FILE) {
            show(MODE_BROWSE);
            return true;
        }
        if (s_mode == MODE_DETAIL) {
            show(MODE_VIEW);
            return true;
        }
    }
    return s_menu_event(self, e);
}

static akn_err_t ir_start(void **state)
{
    (void)state;
    irview_reset();
    (void)irapp_tick_start();
    irview_learn_start(); /* logs/refuses honestly when the receiver is absent */
    return AKN_OK;
}

static void ir_stop(void *state)
{
    (void)state;
    irapp_tick_stop();
    irview_stop();
    irbrowse_stop(); /* the worker is joined before on_stop: nothing is in flight */
    irapp_edit_cancel();
    irsend_stop();
}

/* Re-initialises the one menu for a mode (selection starts at the top).
 * NOTE: the app manager hooks the running screen's on_exit to stop the app
 * (app_manager.c); ui_menu_init() rewrites the whole screen, so a mode switch
 * must carry that hook over or BACK would pop the screen without on_stop. */
static void show(mode_t mode)
{
    void (*on_exit)(akn_screen_t *) = s_menu.screen.on_exit;
    size_t n = 0;
    const ui_menu_item_t *items = items_for(mode, &n);
    s_mode = mode;
    ui_menu_init(&s_menu, title_for(mode), items, n, activate, NULL);
    s_menu.value = value_of;
    s_menu_event = s_menu.screen.on_event;
    s_menu.screen.on_event = ir_event;
    s_menu.screen.on_exit = on_exit;
    akn_ui_invalidate(&s_menu.screen, akn_ui_content_rect());
}

void irapp_show_view(void)
{
    show(MODE_VIEW);
}

void irapp_show_browse(void)
{
    show(MODE_BROWSE);
}

void irapp_show_file(void)
{
    show(MODE_FILE);
}

void irapp_show_detail(void)
{
    show(MODE_DETAIL);
}

void irapp_refresh(void)
{
    if (!s_menu.screen.on_render) {
        return;
    }
    size_t n = 0;
    const ui_menu_item_t *items = items_for(s_mode, &n);
    if (items != s_menu.items || n != s_menu.count) {
        show(s_mode);
        return;
    }
    ui_menu_refresh(&s_menu);
    akn_ui_invalidate(&s_menu.screen, akn_ui_content_rect());
}

static akn_screen_t *ir_screen(void *state)
{
    (void)state;
    show(MODE_VIEW);
    return &s_menu.screen;
}

/* Launcher icon (16x16, 1bpp — ui_menu.h): an LED with rays. */
static const uint8_t k_icon[32] = {
    0x00, 0x00, 0x24, 0x48, 0x12, 0x90, 0x09, 0x20, 0x00, 0x00, 0x07, 0xC0, 0x0F, 0xE0, 0x0F, 0xE0,
    0x0F, 0xE0, 0x0F, 0xE0, 0x1F, 0xF0, 0x04, 0x40, 0x04, 0x40, 0x04, 0x40, 0x04, 0x40, 0x00, 0x00,
};

const akn_app_t app_ir = {
    .id = "ir",
    .title = "IR",
    .category = "Infrared",
    .on_start = ir_start,
    .on_stop = ir_stop,
    .screen = ir_screen,
    .icon = k_icon,
    /* Receiver and transmitter are optional (AKN-0015): the app opens and
     * reports which half is not detected instead of being gated out. */
    .caps_required = 0,
};
