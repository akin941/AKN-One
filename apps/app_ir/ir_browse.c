/*
 * ir_browse.c — the IR app's profile manager and replay confirmation
 * (TASKS.md AKN-0015): `.ir` profiles are listed (invalid files shown and
 * never sent), selecting one opens its action screen with Send / Stop TX /
 * Rename / Delete; save-as, rename and delete validate the name, refuse
 * conflicts case-insensitively and report storage BUSY/exported clearly.
 * Card I/O and profile operations run on the app worker; the UI task only
 * shows the results.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "ir_names.h"
#include "ir_profile.h"
#include "irapp.h"
#include "akn_app.h"
#include "akn_ir.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "ui_dialog.h"

#define NOTE_LISTED 101
#define NOTE_LOADED 102
#define NOTE_FAILED 103
#define NOTE_OP_OK 104
#define NOTE_OP_FAILED 105

typedef enum { OP_NONE, OP_SAVE_AS, OP_RENAME, OP_DELETE } op_t;

/* NOTE: the browse list (about 800 B) and the menu's items live in PSRAM,
 * like app_hid's tables: only the CPU touches them, and the internal floor
 * keeps room for the OTA adapter (ADR-0041 §4). */
static EXT_RAM_BSS_ATTR irbrowse_entry_t s_list[IRAPP_BROWSE_MAX];
static EXT_RAM_BSS_ATTR ui_menu_item_t s_browse_items[IRAPP_BROWSE_MAX + 1];
static ui_menu_item_t s_file_items[6];
static size_t s_count;
static size_t s_pick;   /* the entry selected for the action screen */
static bool s_busy;     /* a list/load/op worker owns irapp_work until it notifies */
static char s_status[24] = "idle";
static op_t s_op;
static bool s_op_reload; /* rename/delete succeeded: list must reload */
static char s_op_from[IR_PROFILE_NAME_MAX + 1];
static char s_op_to[IR_PROFILE_NAME_MAX + 1];
static char s_delete_name[IR_PROFILE_NAME_MAX + 1];

static void notify(int32_t what)
{
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_NOTIFY;
    e.app.arg = what;
    (void)akn_event_publish(&e);
}

void irbrowse_set_status(const char *text)
{
    (void)snprintf(s_status, sizeof s_status, "%s", text != NULL ? text : "");
}

const char *irbrowse_status(void)
{
    return s_status;
}

static const char *storage_why(akn_err_t err)
{
    return err == AKN_ERR_BUSY ? "storage busy: exported over USB" : akn_err_str(err);
}

static const char *state_why(akn_storage_state_t state)
{
    return state == AKN_STORAGE_EXPORTED ? "storage busy: exported over USB"
                                         : akn_storage_state_str(state);
}

static bool collect(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    (void)ctx;
    if (!ir_profile_name_valid(name) || s_count == IRAPP_BROWSE_MAX) {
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

void irbrowse_list_files(void)
{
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
}

static void list_worker(void *ctx)
{
    (void)ctx;
    irbrowse_list_files();
    notify(NOTE_LISTED);
}

static void load_worker(void *ctx)
{
    (void)ctx;
    notify(irapp_load(s_list[s_pick].name, &irapp_work.signal) == AKN_OK ? NOTE_LOADED
                                                                           : NOTE_FAILED);
}

/* ---- profile operations (worker side) --------------------------------- */

typedef struct {
    const char *name;
    bool found;
} exists_ctx_t;

static bool exists_one(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    exists_ctx_t *c = ctx;
    if (ir_profile_same_name(name, c->name)) {
        c->found = true;
        return false;
    }
    return true;
}

static bool profile_exists(const char *name)
{
    exists_ctx_t c = {name, false};
    (void)akn_storage_list(AKN_DIR_CAPTURES, exists_one, &c);
    return c.found;
}

static akn_err_t write_named(const char *name)
{
    size_t n = ir_raw_format(&irapp_work.signal, irapp_work.text, sizeof irapp_work.text);
    if (n == 0) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f));
    akn_err_t err = akn_storage_write(f, irapp_work.text, n);
    if (err != AKN_OK) {
        akn_storage_discard(f);
        return err;
    }
    return akn_storage_close(f);
}

static void save_as_worker(void *ctx)
{
    (void)ctx;
    if (profile_exists(s_op_to)) {
        AKN_LOGW("irapp", "save failed: name exists");
        irbrowse_set_status("name exists");
        notify(NOTE_OP_FAILED);
        return;
    }
    akn_err_t err = write_named(s_op_to);
    if (err == AKN_OK) {
        AKN_LOGI("irapp", "saved %s", s_op_to);
        irbrowse_set_status("saved");
        notify(NOTE_OP_OK);
    } else {
        AKN_LOGW("irapp", "save failed: %s", storage_why(err));
        irbrowse_set_status("failed");
        notify(NOTE_OP_FAILED);
    }
}

static void rename_worker(void *ctx)
{
    (void)ctx;
    if (!profile_exists(s_op_from)) {
        AKN_LOGW("irapp", "rename failed: not found");
        irbrowse_set_status("not found");
        notify(NOTE_OP_FAILED);
        return;
    }
    if (profile_exists(s_op_to)) {
        AKN_LOGW("irapp", "rename failed: name exists");
        irbrowse_set_status("name exists");
        notify(NOTE_OP_FAILED);
        return;
    }
    akn_err_t err = akn_storage_rename(AKN_DIR_CAPTURES, s_op_from, s_op_to);
    if (err == AKN_OK) {
        AKN_LOGI("irapp", "renamed %s -> %s", s_op_from, s_op_to);
        irbrowse_set_status("renamed");
        s_op_reload = true;
        notify(NOTE_OP_OK);
    } else {
        AKN_LOGW("irapp", "rename failed: %s", storage_why(err));
        irbrowse_set_status("failed");
        notify(NOTE_OP_FAILED);
    }
}

static void delete_worker(void *ctx)
{
    (void)ctx;
    akn_err_t err = akn_storage_remove(AKN_DIR_CAPTURES, s_op_from);
    if (err == AKN_OK) {
        AKN_LOGI("irapp", "deleted %s", s_op_from);
        irbrowse_set_status("deleted");
        s_op_reload = true;
        notify(NOTE_OP_OK);
    } else {
        AKN_LOGW("irapp", "delete failed: %s", storage_why(err));
        irbrowse_set_status("failed");
        notify(NOTE_OP_FAILED);
    }
}

/* Common admission for a profile operation: not busy, volume mounted. */
static bool prepare_op(op_t op, const char *opname)
{
    if (s_busy) {
        AKN_LOGI("irapp", "%s refused: busy", opname);
        irbrowse_set_status("busy");
        return false;
    }
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGI("irapp", "%s refused: %s", opname, state_why(state));
        irbrowse_set_status(state == AKN_STORAGE_EXPORTED ? "busy: exported"
                                                           : akn_storage_state_str(state));
        return false;
    }
    s_op = op;
    s_op_reload = false;
    s_busy = true;
    return true;
}

static void op_start_failed(const char *opname, akn_err_t err)
{
    s_busy = false;
    s_op = OP_NONE;
    AKN_LOGW("irapp", "%s refused: %s", opname, akn_err_str(err));
    irbrowse_set_status("failed");
}

void irbrowse_save_as(const ir_signal_t *s, const char *base)
{
    if (s == NULL) {
        AKN_LOGI("irapp", "save refused: nothing captured");
        return;
    }
    const char *why = NULL;
    if (ir_profile_build(base, s_op_to, sizeof s_op_to, &why) != AKN_OK) {
        AKN_LOGI("irapp", "save refused: invalid name (%s)", why != NULL ? why : "name");
        irbrowse_set_status("invalid name");
        return;
    }
    if (!prepare_op(OP_SAVE_AS, "save")) {
        return;
    }
    irapp_work.signal = *s;
    akn_err_t err = akn_app_worker_start(save_as_worker, NULL);
    if (err != AKN_OK) {
        op_start_failed("save", err);
    }
}

void irbrowse_rename(const char *from, const char *base)
{
    if (!ir_profile_name_valid(from)) {
        AKN_LOGI("irapp", "rename refused: invalid name");
        irbrowse_set_status("invalid name");
        return;
    }
    const char *why = NULL;
    if (ir_profile_build(base, s_op_to, sizeof s_op_to, &why) != AKN_OK) {
        AKN_LOGI("irapp", "rename refused: invalid name (%s)", why != NULL ? why : "name");
        irbrowse_set_status("invalid name");
        return;
    }
    if (ir_profile_same_name(from, s_op_to)) {
        AKN_LOGI("irapp", "rename refused: same name");
        irbrowse_set_status("same name");
        return;
    }
    if (!prepare_op(OP_RENAME, "rename")) {
        return;
    }
    (void)snprintf(s_op_from, sizeof s_op_from, "%s", from);
    akn_err_t err = akn_app_worker_start(rename_worker, NULL);
    if (err != AKN_OK) {
        op_start_failed("rename", err);
    }
}

void irbrowse_delete(const char *name)
{
    if (!ir_profile_name_valid(name)) {
        AKN_LOGI("irapp", "delete refused: invalid name");
        irbrowse_set_status("invalid name");
        return;
    }
    if (!prepare_op(OP_DELETE, "delete")) {
        return;
    }
    (void)snprintf(s_op_from, sizeof s_op_from, "%s", name);
    akn_err_t err = akn_app_worker_start(delete_worker, NULL);
    if (err != AKN_OK) {
        op_start_failed("delete", err);
    }
}

/* ---- open / select / action screen ------------------------------------ */

void irbrowse_open(void)
{
    s_count = 0;
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGI("irapp", "browse: %s", state_why(state));
        irbrowse_set_status(state == AKN_STORAGE_EXPORTED ? "busy: exported"
                                                           : akn_storage_state_str(state));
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
    s_op = OP_NONE;
    s_op_reload = false;
    s_status[0] = '\0';
    (void)snprintf(s_status, sizeof s_status, "idle");
}

void irbrowse_forget(void)
{
    s_count = 0;
    irbrowse_set_status("no card");
}

const irbrowse_entry_t *irbrowse_entries(size_t *count)
{
    *count = s_count;
    return s_list;
}

const irbrowse_entry_t *irbrowse_selected(void)
{
    return s_pick < s_count ? &s_list[s_pick] : NULL;
}

const ui_menu_item_t *irbrowse_items(size_t *count)
{
    s_browse_items[0] = (ui_menu_item_t){.label = "Status", .disabled = true};
    for (size_t i = 0; i < s_count && i + 1 < IRAPP_BROWSE_MAX + 1; i++) {
        s_browse_items[i + 1] =
            (ui_menu_item_t){.label = s_list[i].name, .disabled = !s_list[i].valid};
    }
    *count = s_count + 1;
    return s_browse_items;
}

const char *irbrowse_value(size_t index)
{
    if (index == 0) {
        return s_status;
    }
    return index - 1 < s_count ? s_list[index - 1].what : NULL;
}

void irbrowse_activate(size_t index)
{
    if (index == 0 || index - 1 >= s_count || !s_list[index - 1].valid) {
        AKN_LOGI("irapp", "send refused: invalid file");
        return;
    }
    s_pick = index - 1;
    irapp_show_file();
}

const ui_menu_item_t *irbrowse_file_items(size_t *count)
{
    const irbrowse_entry_t *e = irbrowse_selected();
    bool has = e != NULL && e->valid;
    s_file_items[0] = (ui_menu_item_t){.label = "Send",
                                       .disabled = !has || !akn_ir_tx_available()};
    s_file_items[1] = (ui_menu_item_t){.label = "Stop TX", .disabled = !irsend_busy()};
    s_file_items[2] = (ui_menu_item_t){.label = "Rename", .disabled = !has};
    s_file_items[3] = (ui_menu_item_t){.label = "Delete", .disabled = !has};
    s_file_items[4] = (ui_menu_item_t){.label = "TX status", .disabled = true};
    s_file_items[5] = (ui_menu_item_t){.label = "Signal", .disabled = true};
    *count = sizeof s_file_items / sizeof s_file_items[0];
    return s_file_items;
}

const char *irbrowse_file_value(size_t index)
{
    if (index == 4) {
        return irsend_status();
    }
    if (index == 5) {
        const irbrowse_entry_t *e = irbrowse_selected();
        return e != NULL ? e->what : NULL;
    }
    return NULL;
}

static void delete_done(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result != AKN_DIALOG_OK) {
        AKN_LOGI("irapp", "delete cancelled");
        return;
    }
    irbrowse_delete(s_delete_name);
}

static void request_delete(const irbrowse_entry_t *e)
{
    char msg[96];
    (void)snprintf(s_delete_name, sizeof s_delete_name, "%s", e->name);
    (void)snprintf(msg, sizeof msg, "%s will be removed from captures/.", e->name);
    (void)akn_ui_dialog_confirm("Delete profile?", msg, delete_done, NULL);
}

void irbrowse_file_activate(size_t index)
{
    const irbrowse_entry_t *e = irbrowse_selected();
    if (index == 0) {
        if (e == NULL || !e->valid) {
            AKN_LOGI("irapp", "send refused: invalid file");
            return;
        }
        if (!akn_ir_tx_available()) {
            AKN_LOGI("irapp", "send refused: IR transmitter not detected");
            irbrowse_set_status("no transmitter");
            return;
        }
        if (s_busy) {
            AKN_LOGI("irapp", "send refused: busy");
            return;
        }
        s_busy = true;
        if (akn_app_worker_start(load_worker, NULL) != AKN_OK) {
            s_busy = false;
            AKN_LOGW("irapp", "send refused: busy");
        }
    } else if (index == 1) {
        irsend_stop_tx();
    } else if (index == 2) {
        if (e != NULL) {
            irapp_rename_prompt(e->name);
        }
    } else if (index == 3) {
        if (e != NULL) {
            request_delete(e);
        }
    }
}

bool irbrowse_event(const akn_event_t *e)
{
    if (e->type != AKN_EVT_APP_REQUEST || e->app.id != AKN_APP_REQ_NOTIFY ||
        e->app.arg < NOTE_LISTED || e->app.arg > NOTE_OP_FAILED) {
        return false;
    }
    int32_t what = e->app.arg;
    s_busy = false;
    if (what == NOTE_LISTED) {
        AKN_LOGI("irapp", "browse %u files", (unsigned)s_count);
        irapp_show_browse();
    } else if (what == NOTE_LOADED) {
        irsend_confirm(s_list[s_pick].name);
    } else if (what == NOTE_FAILED) {
        AKN_LOGW("irapp", "send refused: cannot read %s", s_list[s_pick].name);
    } else if (what == NOTE_OP_OK || what == NOTE_OP_FAILED) {
        bool reload = what == NOTE_OP_OK && s_op_reload;
        s_op_reload = false;
        s_op = OP_NONE;
        if (reload) {
            irbrowse_open(); /* re-list; its notification shows the screen */
        } else {
            irapp_refresh();
        }
    }
    return true;
}
