/*
 * storage_files.c — Storage app file manager and log export (storage_files.h).
 * All card I/O runs on the app worker; notifications carry only a result
 * token, and the UI reads the static result state afterwards.
 */
#include "storage_files.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "gfx_font.h"
#include "akn_app.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "storage_files_core.h"
#include "ui_dialog.h"
#include "ui_menu.h"

#define NOTE_LIST       200
#define NOTE_VIEW       201
#define NOTE_RENAME     202
#define NOTE_DELETE     203
#define NOTE_LOG_EXPORT 204

#define FM_VALUE_CHARS 16

/* ---- dirs screen ------------------------------------------------------------------------- */

static ui_menu_t s_dirs_menu;
static EXT_RAM_BSS_ATTR ui_menu_item_t s_dirs_items[6];
static char s_dirs_status[40];
static bool (*s_dirs_menu_event)(akn_screen_t *self, const akn_event_t *e);

/* ---- list screen ------------------------------------------------------------------------- */

static ui_menu_t s_list_menu;
static EXT_RAM_BSS_ATTR ui_menu_item_t s_list_items[FM_MAX_ENTRIES + 2];
static char s_list_status[48];
static EXT_RAM_BSS_ATTR char s_list_sizes[FM_MAX_ENTRIES][FM_VALUE_CHARS];
static EXT_RAM_BSS_ATTR fm_entry_t s_list_entries[FM_MAX_ENTRIES];
static size_t s_list_count;
static bool s_list_overflow;
static akn_dir_t s_list_dir;
static bool (*s_list_menu_event)(akn_screen_t *self, const akn_event_t *e);
static akn_err_t s_list_err;

/* ---- file action screen ------------------------------------------------------------------ */

static ui_menu_t s_file_menu;
static EXT_RAM_BSS_ATTR ui_menu_item_t s_file_items[4];
static char s_file_name[FM_ENTRY_NAME_MAX + 1];
static char s_file_size_text[FM_VALUE_CHARS];
static akn_dir_t s_file_dir;
static uint32_t s_file_size;
static bool (*s_file_menu_event)(akn_screen_t *self, const akn_event_t *e);
static akn_err_t s_op_err;

/* ---- read/view buffer (PSRAM: no internal heap cost while browsing) ---------------------- */

static EXT_RAM_BSS_ATTR uint8_t s_read_buf[FM_PREVIEW_BYTES];
static EXT_RAM_BSS_ATTR fm_preview_t s_preview;
static size_t s_view_len;
static uint32_t s_view_file_size;
static akn_err_t s_view_err;
static akn_dir_t s_view_dir;
static char s_view_name[FM_ENTRY_NAME_MAX + 1];

/* ---- text screen ------------------------------------------------------------------------- */

static akn_screen_t s_text_screen;
static size_t s_text_scroll;

/* ---- rename editor ----------------------------------------------------------------------- */

#define EDIT_ALPHABET "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789._-"
#define EDIT_ALPHABET_LEN (sizeof EDIT_ALPHABET - 1u)
#define EDIT_DISP_CHARS   20u

static akn_screen_t s_edit_screen;
static char s_edit_buf[FM_ENTRY_NAME_MAX + 1];
static size_t s_edit_len;
static size_t s_edit_cursor;
static char s_edit_error[24];
static char s_rename_from[FM_ENTRY_NAME_MAX + 1];
static char s_rename_to[FM_ENTRY_NAME_MAX + 1];
static char s_delete_name[FM_ENTRY_NAME_MAX + 1];

/* ---- export result ----------------------------------------------------------------------- */

static char s_export_name[20];
static size_t s_export_bytes;
static akn_err_t s_export_err;

static void invalidate_all(akn_screen_t *self)
{
    akn_ui_invalidate(self, akn_ui_content_rect());
}

static void publish(int32_t note)
{
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_NOTIFY;
    e.app.arg = note;
    (void)akn_event_publish(&e);
}

/* ---- file list worker -------------------------------------------------------------------- */

static bool list_collect(const char *name, uint32_t size, void *ctx)
{
    (void)ctx;
    if (s_list_count >= FM_MAX_ENTRIES) {
        s_list_overflow = true;
        return true;
    }
    fm_entry_t *e = &s_list_entries[s_list_count];
    memset(e, 0, sizeof *e);
    (void)snprintf(e->name, sizeof e->name, "%s", name);
    e->size = size;
    s_list_count++;
    return true;
}

static void list_worker(void *ctx)
{
    (void)ctx;
    s_list_count = 0u;
    s_list_overflow = false;
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        s_list_err = state == AKN_STORAGE_EXPORTED ? AKN_ERR_BUSY : AKN_ERR_STATE;
        AKN_LOGW("storageapp", "files list refused: %s",
                 state == AKN_STORAGE_EXPORTED ? "storage exported over USB"
                                               : "storage unavailable");
        publish(NOTE_LIST);
        return;
    }
    s_list_err = akn_storage_list(s_list_dir, list_collect, NULL);
    if (s_list_err == AKN_OK) {
        fm_entry_sort(s_list_entries, s_list_count);
        AKN_LOGI("storageapp", "files list dir=%s n=%u%s", fm_dir_label(s_list_dir),
                 (unsigned)s_list_count, s_list_overflow ? "+" : "");
    } else {
        AKN_LOGW("storageapp", "files list failed: %s", akn_err_str(s_list_err));
    }
    publish(NOTE_LIST);
}

/* ---- dirs screen ------------------------------------------------------------------------- */

static void open_list_screen(akn_dir_t dir);

static void dirs_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index >= 1u && index <= 5u) {
        open_list_screen((akn_dir_t)(index - 1u));
    }
}

static void dirs_attach(void)
{
    s_dirs_menu_event = s_dirs_menu.screen.on_event;
    s_dirs_menu.screen.on_event = NULL;
}

static bool dirs_event(akn_screen_t *self, const akn_event_t *e);

static void dirs_rebuild(void)
{
    akn_storage_state_t state = akn_storage_state();
    const char *note = fm_storage_note(state);
    bool enabled = state == AKN_STORAGE_MOUNTED;
    if (note != NULL) {
        (void)snprintf(s_dirs_status, sizeof s_dirs_status, "%s", note);
    } else {
        akn_medium_space_t sp;
        char space[32];
        if (akn_storage_space(&sp) == AKN_OK) {
            fm_format_space(sp.free_bytes, sp.total_bytes, space, sizeof space);
            (void)snprintf(s_dirs_status, sizeof s_dirs_status, "%s", space);
        } else {
            (void)snprintf(s_dirs_status, sizeof s_dirs_status, "storage root");
        }
    }
    s_dirs_items[0] = (ui_menu_item_t){.label = s_dirs_status, .disabled = true};
    for (int i = 0; i < 5; i++) {
        s_dirs_items[1 + i] =
            (ui_menu_item_t){.label = fm_dir_label((akn_dir_t)i), .disabled = !enabled};
    }
    ui_menu_init(&s_dirs_menu, "Files", s_dirs_items, 6, dirs_activate, NULL);
    dirs_attach();
    s_dirs_menu.screen.on_event = dirs_event;
}

static bool dirs_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_STORAGE) {
        dirs_rebuild();
        invalidate_all(self);
        return true;
    }
    return s_dirs_menu_event(self, e);
}

static void dirs_refresh(void)
{
    dirs_rebuild();
}

void storage_files_open(void)
{
    dirs_rebuild();
    const char *note = fm_storage_note(akn_storage_state());
    if (note != NULL) {
        AKN_LOGI("storageapp", "files %s", note);
    }
    if (akn_ui_push(&s_dirs_menu.screen) != AKN_OK) {
        AKN_LOGW("storageapp", "files open failed");
    }
}

/* ---- list screen ------------------------------------------------------------------------- */

static const char *list_value(size_t index, void *ctx)
{
    (void)ctx;
    if (index >= 1u && index <= s_list_count) {
        return s_list_sizes[index - 1u];
    }
    return NULL;
}

static void list_activate(size_t index, void *ctx);
static void list_enter(akn_screen_t *self);
static bool list_event(akn_screen_t *self, const akn_event_t *e);

static void list_attach(void)
{
    s_list_menu.value = list_value;
    s_list_menu_event = s_list_menu.screen.on_event;
    s_list_menu.screen.on_event = list_event;
    s_list_menu.screen.on_enter = list_enter;
}

static void list_rebuild(void)
{
    size_t rows = 1u;
    const char *note = fm_storage_note(akn_storage_state());
    if (note != NULL) {
        (void)snprintf(s_list_status, sizeof s_list_status, "%s", note);
        AKN_LOGI("storageapp", "files %s", note);
    } else if (s_list_err == AKN_ERR_BUSY) {
        (void)snprintf(s_list_status, sizeof s_list_status, "storage exported over USB");
    } else if (s_list_err != AKN_OK) {
        (void)snprintf(s_list_status, sizeof s_list_status, "failed: %s",
                       akn_err_str(s_list_err));
    } else if (s_list_count == 0u) {
        (void)snprintf(s_list_status, sizeof s_list_status, "%s: 0 files",
                       fm_dir_label(s_list_dir));
    } else {
        (void)snprintf(s_list_status, sizeof s_list_status, "%s: %u%s files",
                       fm_dir_label(s_list_dir), (unsigned)s_list_count,
                       s_list_overflow ? "+" : "");
    }
    s_list_items[0] = (ui_menu_item_t){.label = s_list_status, .disabled = true};
    if (note != NULL || s_list_err == AKN_ERR_BUSY || s_list_err != AKN_OK) {
        s_list_items[1] = (ui_menu_item_t){.label = "(no files)", .disabled = true};
        rows = 2u;
    } else if (s_list_count == 0u) {
        s_list_items[1] = (ui_menu_item_t){.label = "(empty)", .disabled = true};
        rows = 2u;
    } else {
        for (size_t i = 0; i < s_list_count; i++) {
            fm_format_size(s_list_entries[i].size, s_list_sizes[i], sizeof s_list_sizes[i]);
            s_list_items[1u + i] =
                (ui_menu_item_t){.label = s_list_entries[i].name, .disabled = false};
        }
        rows = 1u + s_list_count;
    }
    ui_menu_init(&s_list_menu, "Files", s_list_items, rows, list_activate, NULL);
    list_attach();
}

static void list_show_loading(void)
{
    (void)snprintf(s_list_status, sizeof s_list_status, "%s: loading...",
                   fm_dir_label(s_list_dir));
    s_list_items[0] = (ui_menu_item_t){.label = s_list_status, .disabled = true};
    s_list_items[1] = (ui_menu_item_t){.label = "(empty)", .disabled = true};
    ui_menu_init(&s_list_menu, "Files", s_list_items, 2, list_activate, NULL);
    list_attach();
}

static void list_reload(void)
{
    s_list_count = 0u;
    s_list_overflow = false;
    s_list_err = AKN_OK;
    if (akn_storage_state() != AKN_STORAGE_MOUNTED) {
        list_rebuild();
        return;
    }
    list_show_loading();
    if (akn_app_worker_start(list_worker, NULL) != AKN_OK) {
        s_list_err = AKN_ERR_BUSY;
        list_rebuild();
    }
}

static bool list_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type == AKN_EVT_APP_REQUEST && e->app.id == AKN_APP_REQ_NOTIFY &&
        e->app.arg == NOTE_LIST) {
        list_rebuild();
        invalidate_all(self);
        return true;
    }
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_STORAGE) {
        dirs_refresh();
        list_reload();
        invalidate_all(self);
        return true;
    }
    bool consumed = s_list_menu_event(self, e);
    if (!consumed && e->type == AKN_EVT_KEY && e->key.key == AKN_KEY_BACK) {
        dirs_refresh();
    }
    return consumed;
}

static void list_enter(akn_screen_t *self)
{
    (void)self;
    list_reload();
}

static void open_list_screen(akn_dir_t dir)
{
    s_list_dir = dir;
    s_list_count = 0u;
    s_list_overflow = false;
    s_list_err = AKN_OK;
    if (akn_storage_state() != AKN_STORAGE_MOUNTED) {
        list_rebuild();
    } else {
        list_show_loading(); /* list_enter starts the worker after the push */
    }
    if (akn_ui_push(&s_list_menu.screen) != AKN_OK) {
        AKN_LOGW("storageapp", "files list open failed");
    }
}

/* ---- text screen ------------------------------------------------------------------------- */

static size_t text_visible(void)
{
    gfx_rect_t c = akn_ui_content_rect();
    int32_t h = (int32_t)c.h - 4 - 14;
    if (h < 12) {
        h = 12;
    }
    return (size_t)(h / 12);
}

static size_t text_line_count(void)
{
    return s_preview.binary ? 1u : s_preview.count;
}

static bool text_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    akn_key_t key = (akn_key_t)e->key.key;
    bool rep = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    if (key == AKN_KEY_BACK) {
        return false; /* akn_ui pops to the file screen */
    }
    if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && rep) {
        size_t vis = text_visible();
        size_t total = text_line_count();
        size_t max = total > vis ? total - vis : 0u;
        if (key == AKN_KEY_DOWN && s_text_scroll < max) {
            s_text_scroll++;
        } else if (key == AKN_KEY_UP && s_text_scroll > 0u) {
            s_text_scroll--;
        }
        invalidate_all(self);
    } else if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && rep) {
        size_t vis = text_visible();
        size_t total = text_line_count();
        size_t max = total > vis ? total - vis : 0u;
        if (key == AKN_KEY_RIGHT) {
            s_text_scroll = s_text_scroll + vis < max ? s_text_scroll + vis : max;
        } else {
            s_text_scroll = s_text_scroll > vis ? s_text_scroll - vis : 0u;
        }
        invalidate_all(self);
    }
    return true;
}

static void text_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, s->clip, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    if (s_preview.binary) {
        (void)gfx_text(s, &gfx_font_mono10, x, y, "binary file", AKN_THEME_FG, AKN_THEME_BG,
                       true);
        char line[40];
        (void)snprintf(line, sizeof line, "size %lu B", (unsigned long)s_view_file_size);
        (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(y + 12), line, AKN_THEME_FG,
                       AKN_THEME_BG, true);
    } else if (s_preview.count == 0u) {
        (void)gfx_text(s, &gfx_font_mono10, x, y, "(empty)", AKN_THEME_FG, AKN_THEME_BG, true);
    } else {
        size_t vis = text_visible();
        for (size_t i = 0; i < vis && s_text_scroll + i < s_preview.count; i++) {
            (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(y + (int16_t)(i * 12u)),
                           s_preview.lines[s_text_scroll + i], AKN_THEME_FG, AKN_THEME_BG, true);
        }
    }
    char footer[48];
    size_t total = text_line_count();
    size_t first = s_text_scroll + 1u;
    size_t last = s_text_scroll + text_visible();
    if (last > total) {
        last = total;
    }
    if (total == 0u) {
        first = 0u;
    }
    if (s_preview.binary) {
        (void)snprintf(footer, sizeof footer, "binary file");
    } else {
        (void)snprintf(footer, sizeof footer, "lines %u-%u/%u%s", (unsigned)first,
                       (unsigned)last, (unsigned)total, s_preview.truncated ? " trunc" : "");
    }
    (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(c.y + c.h - 12), footer,
                   AKN_THEME_DISABLED, AKN_THEME_BG, true);
}

static void show_text_screen(void)
{
    s_text_scroll = 0u;
    s_text_screen = (akn_screen_t){
        .name = "File", .on_event = text_event, .on_render = text_render};
    (void)akn_ui_push(&s_text_screen);
}

/* ---- file action screen ------------------------------------------------------------------ */

static void open_rename_editor(void);
static void start_view_worker(void);
static void start_rename_worker(void);
static void start_delete_worker(const char *name);

static const char *file_value(size_t index, void *ctx)
{
    (void)ctx;
    return index == 0u ? s_file_size_text : NULL;
}

static void delete_confirmed(akn_dialog_result_t result, void *ctx)
{
    (void)ctx;
    if (result == AKN_DIALOG_OK) {
        start_delete_worker(s_delete_name);
    }
}

static void file_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index == 1u) {
        start_view_worker();
    } else if (index == 2u) {
        (void)snprintf(s_edit_buf, sizeof s_edit_buf, "%s", s_file_name);
        s_edit_len = strlen(s_edit_buf);
        s_edit_cursor = s_edit_len;
        s_edit_error[0] = '\0';
        open_rename_editor();
    } else if (index == 3u) {
        (void)snprintf(s_delete_name, sizeof s_delete_name, "%s", s_file_name);
        char msg[112];
        (void)snprintf(msg, sizeof msg, "Delete %s/%s?\nThis cannot be undone.",
                       fm_dir_label(s_file_dir), s_file_name);
        (void)akn_ui_dialog_confirm("Delete file?", msg, delete_confirmed, NULL);
    }
}

static bool file_event(akn_screen_t *self, const akn_event_t *e);

static void file_rebuild(void)
{
    s_file_items[0] = (ui_menu_item_t){.label = s_file_name, .disabled = true};
    s_file_items[1] = (ui_menu_item_t){.label = "View text"};
    s_file_items[2] = (ui_menu_item_t){.label = "Rename..."};
    s_file_items[3] = (ui_menu_item_t){.label = "Delete"};
    ui_menu_init(&s_file_menu, "Files", s_file_items, 4, file_activate, NULL);
    s_file_menu.value = file_value;
    s_file_menu_event = s_file_menu.screen.on_event;
    s_file_menu.screen.on_event = file_event;
}

static void view_worker(void *ctx)
{
    (void)ctx;
    s_view_len = 0u;
    s_view_err = AKN_OK;
    akn_file_t *f = NULL;
    s_view_err = akn_storage_open(s_view_dir, s_view_name, AKN_FILE_READ, &f);
    if (s_view_err == AKN_OK) {
        while (s_view_len < FM_PREVIEW_BYTES) {
            size_t got = 0;
            akn_err_t err =
                akn_storage_read(f, s_read_buf + s_view_len, FM_PREVIEW_BYTES - s_view_len, &got);
            if (err != AKN_OK) {
                s_view_err = err;
                break;
            }
            s_view_len += got;
            if (got == 0u) {
                break;
            }
        }
        akn_err_t cerr = akn_storage_close(f);
        if (s_view_err == AKN_OK) {
            s_view_err = cerr;
        }
    }
    if (s_view_err == AKN_OK) {
        AKN_LOGI("storageapp", "view read bytes=%u", (unsigned)s_view_len);
    } else {
        AKN_LOGW("storageapp", "view failed: %s", akn_err_str(s_view_err));
    }
    publish(NOTE_VIEW);
}

static void start_view_worker(void)
{
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGW("storageapp", "view refused: %s", fm_storage_note(state));
        return;
    }
    s_view_dir = s_file_dir;
    (void)snprintf(s_view_name, sizeof s_view_name, "%s", s_file_name);
    s_view_file_size = s_file_size;
    akn_err_t err = akn_app_worker_start(view_worker, NULL);
    if (err != AKN_OK) {
        AKN_LOGW("storageapp", "view not started: %s", akn_err_str(err));
    }
}

static void rename_worker(void *ctx)
{
    (void)ctx;
    s_op_err = akn_storage_rename(s_file_dir, s_rename_from, s_rename_to);
    if (s_op_err == AKN_OK) {
        AKN_LOGI("storageapp", "rename ok from=%s to=%s", s_rename_from, s_rename_to);
    } else {
        AKN_LOGW("storageapp", "rename failed: %s", akn_err_str(s_op_err));
    }
    publish(NOTE_RENAME);
}

static void start_rename_worker(void)
{
    if (akn_storage_state() != AKN_STORAGE_MOUNTED) {
        s_op_err = AKN_ERR_STATE;
        AKN_LOGW("storageapp", "rename failed: %s", fm_storage_note(akn_storage_state()));
        publish(NOTE_RENAME);
        return;
    }
    akn_err_t err = akn_app_worker_start(rename_worker, NULL);
    if (err != AKN_OK) {
        s_op_err = err;
        AKN_LOGW("storageapp", "rename not started: %s", akn_err_str(err));
    }
}

static void delete_worker(void *ctx)
{
    (void)ctx;
    s_op_err = akn_storage_remove(s_file_dir, s_delete_name);
    if (s_op_err == AKN_OK) {
        AKN_LOGI("storageapp", "delete ok name=%s", s_delete_name);
    } else {
        AKN_LOGW("storageapp", "delete failed: %s", akn_err_str(s_op_err));
    }
    publish(NOTE_DELETE);
}

static void start_delete_worker(const char *name)
{
    if (name != s_delete_name) {
        (void)snprintf(s_delete_name, sizeof s_delete_name, "%s", name);
    }
    if (akn_storage_state() != AKN_STORAGE_MOUNTED) {
        s_op_err = AKN_ERR_STATE;
        AKN_LOGW("storageapp", "delete failed: %s", fm_storage_note(akn_storage_state()));
        publish(NOTE_DELETE);
        return;
    }
    akn_err_t err = akn_app_worker_start(delete_worker, NULL);
    if (err != AKN_OK) {
        s_op_err = err;
        AKN_LOGW("storageapp", "delete not started: %s", akn_err_str(err));
    }
}

static void alert_err(const char *title, akn_err_t err)
{
    char msg[64];
    (void)snprintf(msg, sizeof msg, "%s", akn_err_str(err));
    (void)akn_ui_dialog_alert(title, msg, NULL, NULL);
}

static bool file_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type == AKN_EVT_APP_REQUEST && e->app.id == AKN_APP_REQ_NOTIFY) {
        if (e->app.arg == NOTE_VIEW) {
            if (s_view_err != AKN_OK) {
                alert_err("Open failed", s_view_err);
            } else {
                int cols = (int)akn_ui_text_cols(gfx_font_mono10.w, false);
                fm_preview_build(s_read_buf, s_view_len, s_view_file_size, cols, &s_preview);
                AKN_LOGI("storageapp", "view lines=%u binary=%u trunc=%u",
                         (unsigned)s_preview.count, s_preview.binary ? 1u : 0u,
                         s_preview.truncated ? 1u : 0u);
                show_text_screen();
            }
            return true;
        }
        if (e->app.arg == NOTE_RENAME) {
            if (s_op_err == AKN_OK) {
                (void)akn_ui_pop(); /* file -> list */
                list_reload();
                invalidate_all(&s_list_menu.screen);
            } else {
                alert_err("Rename failed", s_op_err);
            }
            return true;
        }
        if (e->app.arg == NOTE_DELETE) {
            if (s_op_err == AKN_OK) {
                (void)akn_ui_pop(); /* file -> list */
                list_reload();
                invalidate_all(&s_list_menu.screen);
            } else {
                alert_err("Delete failed", s_op_err);
            }
            return true;
        }
        return true;
    }
    if (e->type == AKN_EVT_SYSTEM && e->system.id == AKN_SYS_STORAGE) {
        dirs_refresh();
        return true;
    }
    if (s_file_menu_event == NULL) {
        return false;
    }
    return s_file_menu_event(self, e);
}

static void open_file_screen(akn_dir_t dir, const char *name, uint32_t size)
{
    s_file_dir = dir;
    s_file_size = size;
    (void)snprintf(s_file_name, sizeof s_file_name, "%s", name);
    fm_format_size(size, s_file_size_text, sizeof s_file_size_text);
    file_rebuild();
    if (akn_ui_push(&s_file_menu.screen) != AKN_OK) {
        AKN_LOGW("storageapp", "file screen open failed");
    }
}

/* ---- rename editor ----------------------------------------------------------------------- */

static int alphabet_index(char c)
{
    for (size_t i = 0; i < EDIT_ALPHABET_LEN; i++) {
        if (EDIT_ALPHABET[i] == c) {
            return (int)i;
        }
    }
    return -1;
}

static void edit_adjust(int dir)
{
    s_edit_error[0] = '\0';
    if (s_edit_cursor < s_edit_len) {
        int idx = alphabet_index(s_edit_buf[s_edit_cursor]);
        size_t base = idx < 0 ? 0u : (size_t)idx;
        size_t next = dir > 0 ? (base + 1u) % EDIT_ALPHABET_LEN
                              : (base + EDIT_ALPHABET_LEN - 1u) % EDIT_ALPHABET_LEN;
        s_edit_buf[s_edit_cursor] = EDIT_ALPHABET[next];
        return;
    }
    if (s_edit_len < FM_ENTRY_NAME_MAX) {
        s_edit_buf[s_edit_len++] = EDIT_ALPHABET[0];
        s_edit_buf[s_edit_len] = '\0';
        s_edit_cursor = s_edit_len - 1u;
    }
}

static void edit_delete(void)
{
    if (s_edit_len == 0u) {
        return;
    }
    s_edit_error[0] = '\0';
    if (s_edit_cursor >= s_edit_len) {
        s_edit_cursor = s_edit_len - 1u;
    }
    memmove(&s_edit_buf[s_edit_cursor], &s_edit_buf[s_edit_cursor + 1u],
            s_edit_len - s_edit_cursor - 1u);
    s_edit_len--;
    s_edit_buf[s_edit_len] = '\0';
    if (s_edit_cursor > s_edit_len) {
        s_edit_cursor = s_edit_len;
    }
}

static void edit_display(char *out, size_t n)
{
    size_t start =
        s_edit_cursor > EDIT_DISP_CHARS / 2u ? s_edit_cursor - EDIT_DISP_CHARS / 2u : 0u;
    size_t stop = start + EDIT_DISP_CHARS;
    if (stop > s_edit_len) {
        stop = s_edit_len;
    }
    size_t o = 0;
    for (size_t i = start; i < stop && o + 4u < n; i++) {
        if (i == s_edit_cursor) {
            out[o++] = '[';
            out[o++] = s_edit_buf[i];
            out[o++] = ']';
        } else {
            out[o++] = s_edit_buf[i];
        }
    }
    if (s_edit_cursor == s_edit_len && o + 4u < n) {
        out[o++] = '[';
        out[o++] = '_';
        out[o++] = ']';
    }
    out[o] = '\0';
}

static void edit_confirm(void)
{
    s_edit_buf[s_edit_len] = '\0';
    if (!fm_name_valid(s_edit_buf)) {
        (void)snprintf(s_edit_error, sizeof s_edit_error, "invalid name");
        AKN_LOGW("storageapp", "rename rejected: invalid name");
        invalidate_all(&s_edit_screen);
        return;
    }
    if (strcmp(s_edit_buf, s_file_name) == 0) {
        (void)snprintf(s_edit_error, sizeof s_edit_error, "same name");
        invalidate_all(&s_edit_screen);
        return;
    }
    (void)snprintf(s_rename_from, sizeof s_rename_from, "%s", s_file_name);
    (void)snprintf(s_rename_to, sizeof s_rename_to, "%s", s_edit_buf);
    (void)akn_ui_pop(); /* editor -> file screen */
    start_rename_worker();
}

static bool edit_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    akn_key_t key = (akn_key_t)e->key.key;
    bool rep = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && rep) {
        edit_adjust(key == AKN_KEY_DOWN ? 1 : -1);
        invalidate_all(self);
        return true;
    }
    if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && rep) {
        if (key == AKN_KEY_LEFT && s_edit_cursor > 0u) {
            s_edit_cursor--;
        } else if (key == AKN_KEY_RIGHT && s_edit_cursor < s_edit_len) {
            s_edit_cursor++;
        }
        invalidate_all(self);
        return true;
    }
    if (key == AKN_KEY_OK) {
        if (e->key.action == AKN_KEY_SHORT) {
            edit_confirm();
        } else if (e->key.action == AKN_KEY_LONG) {
            edit_delete();
            invalidate_all(self);
        }
        return true;
    }
    if (key == AKN_KEY_BACK && e->key.action == AKN_KEY_SHORT) {
        AKN_LOGI("storageapp", "rename cancelled");
        (void)akn_ui_pop();
        return true;
    }
    return true;
}

static void edit_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    (void)gfx_text(s, &gfx_font_mono16, x, y, "Rename file", AKN_THEME_ACCENT, AKN_THEME_BG, true);
    y = (int16_t)(y + 22);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "Name [A-Za-z0-9._-]", AKN_THEME_FG, AKN_THEME_BG,
                   true);
    y = (int16_t)(y + 14);
    char disp[EDIT_DISP_CHARS * 3u + 4u];
    edit_display(disp, sizeof disp);
    (void)gfx_text(s, &gfx_font_mono16, x, y, disp, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 22);
    char line[40];
    (void)snprintf(line, sizeof line, "len %u/%u", (unsigned)s_edit_len,
                   (unsigned)FM_ENTRY_NAME_MAX);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 14);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "L/R move  U/D char", AKN_THEME_FG, AKN_THEME_BG,
                   true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "Hold OK delete", AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "OK save  BACK cancel", AKN_THEME_FG, AKN_THEME_BG,
                   true);
    if (s_edit_error[0] != '\0') {
        y = (int16_t)(y + 14);
        (void)gfx_text(s, &gfx_font_mono10, x, y, s_edit_error, AKN_THEME_ERROR, AKN_THEME_BG,
                       true);
    }
}

static void open_rename_editor(void)
{
    s_edit_screen =
        (akn_screen_t){.name = "Rename", .on_event = edit_event, .on_render = edit_render};
    if (akn_ui_push(&s_edit_screen) != AKN_OK) {
        AKN_LOGW("storageapp", "rename editor failed: UI busy");
        return;
    }
    AKN_LOGI("storageapp", "rename prompt");
}

/* ---- list activation --------------------------------------------------------------------- */

static void list_activate(size_t index, void *ctx)
{
    (void)ctx;
    if (index < 1u || index > s_list_count) {
        return;
    }
    akn_dir_t dir = s_list_dir;
    const fm_entry_t *e = &s_list_entries[index - 1u];
    open_file_screen(dir, e->name, e->size);
}

/* ---- log export -------------------------------------------------------------------------- */

static bool export_scan_cb(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    unsigned *best = ctx;
    unsigned n = fm_export_parse(name);
    if (n > *best) {
        *best = n;
    }
    return true;
}

static void export_worker(void *ctx)
{
    (void)ctx;
    s_export_err = AKN_OK;
    s_export_name[0] = '\0';
    s_export_bytes = 0u;
    unsigned best = 0u;
    s_export_err = akn_storage_list(AKN_DIR_LOGS, export_scan_cb, &best);
    if (s_export_err != AKN_OK) {
        AKN_LOGW("storageapp", "log export failed: %s", akn_err_str(s_export_err));
        publish(NOTE_LOG_EXPORT);
        return;
    }
    if (best >= 9999u || !fm_export_name(best + 1u, s_export_name, sizeof s_export_name)) {
        s_export_err = AKN_ERR_NO_SPACE;
        AKN_LOGW("storageapp", "log export failed: no free number");
        publish(NOTE_LOG_EXPORT);
        return;
    }
    akn_log_ring_info_t info;
    akn_log_ring_info(&info);
    size_t cap = info.capacity > 0u ? info.capacity : 4096u;
    if (cap > 16384u) {
        cap = 16384u;
    }
    char *buf = malloc(cap);
    if (buf == NULL) {
        s_export_err = AKN_ERR_NO_MEM;
        publish(NOTE_LOG_EXPORT);
        return;
    }
    size_t got = akn_log_ring_tail(buf, cap);
    akn_file_t *f = NULL;
    s_export_err = akn_storage_open(AKN_DIR_LOGS, s_export_name, AKN_FILE_WRITE_ATOMIC, &f);
    size_t bytes = 0u;
    if (s_export_err == AKN_OK) {
        static const char k_header[] = FM_EXPORT_HEADER;
        static const char k_empty[] = FM_EXPORT_EMPTY;
        akn_err_t err = akn_storage_write(f, k_header, sizeof k_header - 1u);
        if (err == AKN_OK) {
            bytes = sizeof k_header - 1u;
            const char *body = got > 0u ? buf : k_empty;
            size_t blen = got > 0u ? got : sizeof k_empty - 1u;
            err = akn_storage_write(f, body, blen);
            if (err == AKN_OK) {
                bytes += blen;
            }
        }
        akn_err_t cerr = akn_storage_close(f);
        if (err != AKN_OK) {
            s_export_err = err;
        } else if (cerr != AKN_OK) {
            s_export_err = cerr;
        }
    }
    free(buf);
    if (s_export_err == AKN_OK) {
        s_export_bytes = bytes;
        AKN_LOGI("storageapp", "log export ok name=logs/%s bytes=%u", s_export_name,
                 (unsigned)bytes);
    } else {
        AKN_LOGW("storageapp", "log export failed: %s", akn_err_str(s_export_err));
    }
    publish(NOTE_LOG_EXPORT);
}

void storage_log_export_start(void)
{
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        const char *note = fm_storage_note(state);
        AKN_LOGW("storageapp", "log export refused: %s", note != NULL ? note : "unavailable");
        (void)akn_ui_dialog_alert("Log export", note != NULL ? note : "storage unavailable", NULL,
                                  NULL);
        return;
    }
    akn_err_t err = akn_app_worker_start(export_worker, NULL);
    if (err != AKN_OK) {
        AKN_LOGW("storageapp", "log export not started: %s", akn_err_str(err));
        return;
    }
    AKN_LOGI("storageapp", "log export start");
}

bool storage_files_root_notify(akn_screen_t *self, int32_t arg)
{
    (void)self;
    if (arg != NOTE_LOG_EXPORT) {
        return false;
    }
    if (s_export_err == AKN_OK) {
        char msg[64];
        (void)snprintf(msg, sizeof msg, "logs/%s (%u B)", s_export_name,
                       (unsigned)s_export_bytes);
        (void)akn_ui_dialog_alert("Log export", msg, NULL, NULL);
    } else {
        char msg[48];
        (void)snprintf(msg, sizeof msg, "%s", akn_err_str(s_export_err));
        (void)akn_ui_dialog_alert("Log export failed", msg, NULL, NULL);
    }
    return true;
}
