/*
 * subghz_files.c — the Sub-GHz app's card I/O (TASKS.md AKN-0603, docs/subghz-format.md):
 * a capture is written as the next free captures/rf_NNNN.rf, atomically and streamed through
 * a small chunk, and a saved file is read back through the strict incremental parser; both
 * run on the app worker, the card is never touched from the UI task. The one 8 kB symbol
 * buffer is allocated here, the first time it is needed, and freed when the app stops.
 *
 * NOTE: the UI task alone changes `s_busy`; the worker only publishes a notification when it
 * is done, and what it wrote is read after that notification (the event queue orders them).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "esp_attr.h"
#include "akn_app.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "subghzapp.h"

#define NOTE_BASE 200 /* AKN_APP_REQ_NOTIFY args: NOTE_BASE + sgfile_note_t */
#define CHUNK     256 /* file bytes streamed at a time */

static subghz_sym_t *s_buf;
static bool s_busy; /* a worker owns the buffer, the save description and the list */
static subghz_raw_t s_save_raw;
static char s_pending_name[16]; /* what the worker saved; s_saved follows on the notification */
static char s_saved[16];
static EXT_RAM_BSS_ATTR sgfile_entry_t s_list[SGAPP_LIST_MAX];
static size_t s_count;
static size_t s_pick;
static subghz_raw_t s_loaded;
static char s_loaded_name[16];

subghz_sym_t *sgfile_buffer(void)
{
    if (s_buf == NULL) {
        s_buf = malloc(SUBGHZ_RAW_MAX_SYMBOLS * sizeof s_buf[0]);
    }
    return s_buf;
}

subghz_sym_t *sgfile_symbols(void)
{
    return s_buf;
}

void sgfile_stop(void)
{
    free(s_buf);
    s_buf = NULL;
    s_busy = false;
    s_count = 0;
    s_saved[0] = '\0';
    memset(&s_loaded, 0, sizeof s_loaded);
}

bool sgfile_busy(void)
{
    return s_busy;
}

static void notify(sgfile_note_t what)
{
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_NOTIFY;
    e.app.arg = NOTE_BASE + (int32_t)what;
    (void)akn_event_publish(&e);
}

bool sgfile_event(const akn_event_t *e, sgfile_note_t *what)
{
    if (e->type != AKN_EVT_APP_REQUEST || e->app.id != AKN_APP_REQ_NOTIFY ||
        e->app.arg <= NOTE_BASE + (int32_t)SGFILE_NOTE_NONE ||
        e->app.arg > NOTE_BASE + (int32_t)SGFILE_NOTE_OPEN_FAILED) {
        return false;
    }
    *what = (sgfile_note_t)(e->app.arg - NOTE_BASE);
    s_busy = false;
    if (*what == SGFILE_NOTE_SAVED) {
        (void)snprintf(s_saved, sizeof s_saved, "%s", s_pending_name);
    }
    return true;
}

/* ---- save ---------------------------------------------------------------------------- */

static bool scan(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    subghz_name_scan(ctx, name);
    return true;
}

static akn_err_t write_one(char *name, size_t len)
{
    uint32_t highest = 0;
    AKN_CHECK_RET(akn_storage_list(AKN_DIR_CAPTURES, scan, &highest));
    AKN_CHECK_RET(subghz_name_next(highest, name, len));
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f));
    char chunk[CHUNK];
    size_t cursor = 0;
    for (;;) {
        size_t n = 0;
        akn_err_t err = subghz_raw_format(&s_save_raw, &cursor, chunk, sizeof chunk, &n);
        if (err == AKN_OK && n > 0) {
            err = akn_storage_write(f, chunk, n);
        }
        if (err != AKN_OK) {
            akn_storage_discard(f);
            return err;
        }
        if (n == 0) {
            return akn_storage_close(f);
        }
    }
}

static void save_worker(void *ctx)
{
    (void)ctx;
    char name[16];
    akn_err_t err = write_one(name, sizeof name);
    if (err == AKN_OK) {
        (void)snprintf(s_pending_name, sizeof s_pending_name, "%s", name);
        AKN_LOGI("subghzapp", "saved %s (%u sym) hash 0x%08x", name, (unsigned)s_save_raw.n,
                   (unsigned)subghz_raw_hash(s_save_raw.sym, s_save_raw.n));
        notify(SGFILE_NOTE_SAVED);
    } else {
        AKN_LOGW("subghzapp", "save failed: %s", akn_err_str(err));
        notify(SGFILE_NOTE_SAVE_FAILED);
    }
}

void sgfile_save(const subghz_raw_t *raw)
{
    akn_storage_state_t state = akn_storage_state();
    if (raw == NULL || !subghz_raw_valid(raw)) {
        AKN_LOGI("subghzapp", "save refused: nothing captured");
    } else if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGI("subghzapp", "save refused: %s", akn_storage_state_str(state));
    } else if (s_busy) {
        AKN_LOGI("subghzapp", "save refused: busy");
    } else {
        s_save_raw = *raw;
        s_busy = true;
        akn_err_t err = akn_app_worker_start(save_worker, NULL);
        if (err != AKN_OK) {
            s_busy = false;
            AKN_LOGW("subghzapp", "save refused: %s", akn_err_str(err));
        }
    }
}

const char *sgfile_saved_name(void)
{
    return s_saved;
}

void sgfile_forget_save(void)
{
    s_saved[0] = '\0';
}

/* ---- list and open ----------------------------------------------------------------------- */

/* Keeps the newest SGAPP_LIST_MAX capture names, highest number first. */
static bool collect(const char *name, uint32_t size, void *ctx)
{
    (void)ctx;
    uint32_t num = subghz_name_number(name);
    size_t at = 0;
    while (at < s_count && subghz_name_number(s_list[at].name) > num) {
        at++;
    }
    if (num == 0 || at == SGAPP_LIST_MAX) {
        return true;
    }
    size_t last = s_count < SGAPP_LIST_MAX ? s_count : SGAPP_LIST_MAX - 1;
    memmove(&s_list[at + 1], &s_list[at], (last - at) * sizeof s_list[0]);
    (void)snprintf(s_list[at].name, sizeof s_list[at].name, "%s", name);
    s_list[at].size = size;
    s_count = s_count < SGAPP_LIST_MAX ? s_count + 1 : SGAPP_LIST_MAX;
    return true;
}

static void list_worker(void *ctx)
{
    (void)ctx;
    s_count = 0;
    akn_err_t err = akn_storage_list(AKN_DIR_CAPTURES, collect, NULL);
    if (err != AKN_OK) {
        s_count = 0;
        AKN_LOGW("subghzapp", "saved: %s", akn_err_str(err));
    }
    notify(SGFILE_NOTE_LISTED);
}

void sgfile_list(void)
{
    akn_storage_state_t state = akn_storage_state();
    if (s_busy) {
        return;
    }
    s_count = 0;
    if (state != AKN_STORAGE_MOUNTED) {
        AKN_LOGI("subghzapp", "saved: %s", akn_storage_state_str(state));
        notify(SGFILE_NOTE_LISTED); /* an empty list says the same on screen */
        return;
    }
    s_busy = true;
    akn_err_t err = akn_app_worker_start(list_worker, NULL);
    if (err != AKN_OK) {
        AKN_LOGW("subghzapp", "saved: %s", akn_err_str(err));
        notify(SGFILE_NOTE_LISTED); /* clears s_busy with the rest of the notifications */
    }
}

const sgfile_entry_t *sgfile_entries(size_t *count)
{
    *count = s_count;
    return s_list;
}

static akn_err_t load_one(const char *name)
{
    subghz_raw_parser_t p;
    subghz_raw_parser_init(&p, s_buf, SUBGHZ_RAW_MAX_SYMBOLS);
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_READ, &f));
    char chunk[CHUNK];
    akn_err_t err = AKN_OK;
    size_t got = 1;
    while (err == AKN_OK && got > 0) {
        err = akn_storage_read(f, chunk, sizeof chunk, &got);
        if (err == AKN_OK && got > 0) {
            err = subghz_raw_parser_feed(&p, chunk, got);
        }
    }
    akn_err_t cerr = akn_storage_close(f);
    AKN_CHECK_RET(err);
    AKN_CHECK_RET(cerr);
    return subghz_raw_parser_finish(&p, &s_loaded);
}

static void load_worker(void *ctx)
{
    (void)ctx;
    const char *name = s_list[s_pick].name;
    akn_err_t err = load_one(name);
    if (err != AKN_OK) {
        memset(&s_loaded, 0, sizeof s_loaded);
        AKN_LOGW("subghzapp", "open failed: %s: %s", name, akn_err_str(err));
        notify(SGFILE_NOTE_OPEN_FAILED);
        return;
    }
    subghz_hist_t h;
    char text[128];
    subghz_hist(s_loaded.sym, s_loaded.n, &h);
    sgview_hist_text(&h, text, sizeof text);
    (void)snprintf(s_loaded_name, sizeof s_loaded_name, "%s", name);
    AKN_LOGI("subghzapp", "opened %s (%u sym) hash 0x%08x", name, (unsigned)s_loaded.n,
               (unsigned)subghz_raw_hash(s_loaded.sym, s_loaded.n));
    AKN_LOGI("subghzapp", "hist %s", text);
    notify(SGFILE_NOTE_OPENED);
}

void sgfile_open(size_t index)
{
    if (index >= s_count || s_busy) {
        return;
    }
    if (sgfile_buffer() == NULL) {
        AKN_LOGW("subghzapp", "open failed: no memory");
        return;
    }
    s_pick = index;
    s_busy = true;
    akn_err_t err = akn_app_worker_start(load_worker, NULL);
    if (err != AKN_OK) {
        s_busy = false;
        AKN_LOGW("subghzapp", "open failed: %s", akn_err_str(err));
    }
}

const subghz_raw_t *sgfile_loaded(void)
{
    return &s_loaded;
}

const char *sgfile_loaded_name(void)
{
    return s_loaded_name;
}

void sgfile_forget(void)
{
    s_count = 0;
}
