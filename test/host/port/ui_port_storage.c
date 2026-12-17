/*
 * ui_port_storage.c — host UI test port: settable akn_storage backend
 * with an in-memory captures/ directory (ui_port_storage.h). akn_storage_state_str() is the
 * production one (storage_core.c), linked alongside.
 */
#include <stdio.h>
#include <string.h>
#include "akn_event.h"
#include "ui_port_storage.h"

static akn_storage_state_t s_state = AKN_STORAGE_NOT_FITTED;
static akn_medium_space_t s_space;
static int s_ejects, s_mounts, s_exports, s_export_stops;
static akn_err_t s_export_result = AKN_OK;

void ui_port_storage_set(akn_storage_state_t state, uint64_t total, uint64_t free_bytes)
{
    s_state = state;
    s_space.total_bytes = total;
    s_space.free_bytes = free_bytes;
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_STORAGE;
    e.system.arg = (int32_t)state;
    (void)akn_event_publish(&e);
}

int ui_port_storage_ejects(void)
{
    return s_ejects;
}

int ui_port_storage_mounts(void)
{
    return s_mounts;
}

int ui_port_storage_exports(void)
{
    return s_exports;
}

int ui_port_storage_export_stops(void)
{
    return s_export_stops;
}

void ui_port_storage_set_export_result(akn_err_t err)
{
    s_export_result = err;
}

akn_err_t akn_storage_init(void)
{
    return AKN_OK;
}

const char *akn_storage_medium_name(void)
{
    return "flash-fat";
}

akn_storage_state_t akn_storage_state(void)
{
    return s_state;
}

akn_err_t akn_storage_space(akn_medium_space_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_STORAGE_MOUNTED) {
        return AKN_ERR_STATE;
    }
    *out = s_space;
    return AKN_OK;
}

akn_err_t akn_storage_request_eject(void)
{
    s_ejects++;
    return AKN_OK;
}

akn_err_t akn_storage_request_mount(void)
{
    s_mounts++;
    return AKN_OK;
}

akn_err_t akn_storage_request_export(void)
{
    s_exports++;
    return AKN_OK;
}

akn_err_t akn_storage_request_export_stop(void)
{
    s_export_stops++;
    return AKN_OK;
}

akn_err_t akn_storage_export_result(void)
{
    return s_export_result;
}

/* ---- captures/ in memory ---- */
#define FILES     20
#define NAME_MAX_ 40 /* akn_storage names are up to 32 chars + NUL */
#define TEXT_MAX  16384 /* buffer; the default per-file limit stays 2048 for existing tests */
static size_t s_text_max = 2048;

void ui_port_storage_set_text_max(size_t n)
{
    if (n > 16 && n <= TEXT_MAX) {
        s_text_max = n;
    }
}

static struct {
    bool used;
    akn_dir_t dir;
    char name[NAME_MAX_];
    char text[TEXT_MAX];
    size_t len;
} s_files[FILES];

struct akn_file {
    int idx;
    size_t pos;
    bool write;
};
static struct akn_file s_handle;
static bool s_handle_open;

static int find(akn_dir_t dir, const char *name)
{
    for (int i = 0; i < FILES; i++) {
        if (s_files[i].used && s_files[i].dir == dir && strcmp(s_files[i].name, name) == 0) {
            return i;
        }
    }
    return -1;
}

static int put(akn_dir_t dir, const char *name, const char *text, size_t len)
{
    int i = find(dir, name);
    for (int j = 0; i < 0 && j < FILES; j++) {
        if (!s_files[j].used) {
            i = j;
        }
    }
    if (i < 0 || strlen(name) >= NAME_MAX_ || len >= s_text_max) {
        return -1;
    }
    s_files[i].used = true;
    s_files[i].dir = dir;
    snprintf(s_files[i].name, sizeof s_files[i].name, "%s", name);
    memcpy(s_files[i].text, text, len);
    s_files[i].text[len] = '\0';
    s_files[i].len = len;
    return i;
}

void ui_port_storage_add_file(const char *name, const char *text)
{
    ui_port_storage_add_file_in(AKN_DIR_CAPTURES, name, text);
}

void ui_port_storage_add_file_in(akn_dir_t dir, const char *name, const char *text)
{
    (void)put(dir, name, text, strlen(text));
}

void ui_port_storage_clear_files(void)
{
    memset(s_files, 0, sizeof s_files);
}

const char *ui_port_storage_file(const char *name)
{
    return ui_port_storage_file_in(AKN_DIR_CAPTURES, name);
}

const char *ui_port_storage_file_in(akn_dir_t dir, const char *name)
{
    int i = find(dir, name);
    return i < 0 ? NULL : s_files[i].text;
}

static akn_err_t state_err(void)
{
    return s_state == AKN_STORAGE_EXPORTED ? AKN_ERR_BUSY : AKN_ERR_STATE;
}

akn_err_t akn_storage_open(akn_dir_t dir, const char *name, akn_file_mode_t mode,
                               akn_file_t **out)
{
    if (name == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_STORAGE_MOUNTED || s_handle_open) {
        return state_err();
    }
    bool write = mode != AKN_FILE_READ;
    int i = write ? put(dir, name, "", 0) : find(dir, name);
    if (i < 0) {
        return write ? AKN_ERR_NO_MEM : AKN_ERR_NOT_FOUND;
    }
    s_handle = (struct akn_file){.idx = i, .pos = 0, .write = write};
    s_handle_open = true;
    *out = &s_handle;
    return AKN_OK;
}

akn_err_t akn_storage_read(akn_file_t *f, void *buf, size_t len, size_t *got)
{
    if (f != &s_handle || !s_handle_open || f->write || buf == NULL || got == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t left = s_files[f->idx].len - f->pos;
    size_t n = len < left ? len : left;
    memcpy(buf, s_files[f->idx].text + f->pos, n);
    f->pos += n;
    *got = n;
    return AKN_OK;
}

akn_err_t akn_storage_write(akn_file_t *f, const void *buf, size_t len)
{
    if (f != &s_handle || !s_handle_open || !f->write || buf == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_files[f->idx].len + len >= s_text_max) {
        return AKN_ERR_NO_MEM;
    }
    memcpy(s_files[f->idx].text + s_files[f->idx].len, buf, len);
    s_files[f->idx].len += len;
    s_files[f->idx].text[s_files[f->idx].len] = '\0';
    return AKN_OK;
}

akn_err_t akn_storage_close(akn_file_t *f)
{
    if (f != &s_handle || !s_handle_open) {
        return AKN_ERR_INVALID_ARG;
    }
    s_handle_open = false;
    return AKN_OK;
}

void akn_storage_discard(akn_file_t *f)
{
    if (f == &s_handle && s_handle_open) {
        s_files[f->idx].used = false;
        s_handle_open = false;
    }
}

akn_err_t akn_storage_remove(akn_dir_t dir, const char *name)
{
    if (name == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_STORAGE_MOUNTED) {
        return state_err();
    }
    int i = find(dir, name);
    if (i < 0) {
        return AKN_ERR_NOT_FOUND;
    }
    s_files[i].used = false;
    return AKN_OK;
}

akn_err_t akn_storage_rename(akn_dir_t dir, const char *from, const char *to)
{
    if (from == NULL || to == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_STORAGE_MOUNTED) {
        return state_err();
    }
    int i = find(dir, from);
    if (i < 0) {
        return AKN_ERR_NOT_FOUND;
    }
    if (find(dir, to) >= 0) {
        return AKN_ERR_STATE;
    }
    snprintf(s_files[i].name, sizeof s_files[i].name, "%s", to);
    return AKN_OK;
}

akn_err_t akn_storage_list(akn_dir_t dir, akn_storage_list_fn fn, void *ctx)
{
    if (fn == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_STORAGE_MOUNTED) {
        return state_err();
    }
    for (int i = 0; i < FILES; i++) {
        if (s_files[i].used && s_files[i].dir == dir &&
            !fn(s_files[i].name, (uint32_t)s_files[i].len, ctx)) {
            break;
        }
    }
    return AKN_OK;
}
