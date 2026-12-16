/*
 * hid_work.c — the USB HID app's worker (TASKS.md STARK-1206, ADR-0036): one job at a time on the
 * app worker. The scripts are the user's own files in /stark/scripts on the card; a load reads
 * one (at most 4 096 bytes, else the policy refuses it by size without reading it) and hands it
 * to stark_hid. The run blocks here; the record goes to the next free logs/hid_NNNN.txt,
 * written atomically from the pure formatter (hid_record) and read back with its length and
 * FNV-1a hash compared. No script content reaches the console or the record.
 *
 * NOTE: the UI task alone changes `s_busy`; the worker publishes one notification when done, and
 * its results are read after that notification (the event queue orders them).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_attr.h"
#include "hid_record.h"
#include "hidapp.h"
#include "stark_app.h"
#include "stark_storage.h"

#define READ_CHUNK 128

/* NOTE: the file's bytes (4 KB) in PSRAM, like stark_hid's own copy: the internal floor stays. */
static EXT_RAM_BSS_ATTR char s_file[HID_POLICY_MAX_BYTES];
typedef struct {
    char name[HIDAPP_NAME_MAX]; /* first: the list sorts on it */
    uint32_t size;
} script_t;

/* NOTE: the list (about 600 B) in PSRAM too: the USB stack's own state must be internal, so
 * the app keeps its tables out of the internal floor (ADR-0036 addendum). */
static EXT_RAM_BSS_ATTR script_t s_scripts[HIDAPP_SCRIPTS_MAX];
static size_t s_count;
static size_t s_selected;
static char s_loaded[HIDAPP_NAME_MAX];
static uint32_t s_loaded_bytes;
static uint32_t s_loaded_hash;
static stark_hid_info_t s_info;
static hid_outcome_t s_outcome;
static bool s_has_outcome;
static volatile bool s_abort;
static hidapp_done_t s_done;
static bool s_busy;
static hidapp_job_t s_job;

size_t hidapp_script_count(void)
{
    return s_count;
}

const char *hidapp_script_name(size_t i)
{
    return i < s_count ? s_scripts[i].name : "";
}

void hidapp_select(size_t index)
{
    s_selected = index;
}

const char *hidapp_loaded(void)
{
    return s_loaded[0] != '\0' ? s_loaded : NULL;
}

const stark_hid_info_t *hidapp_info(void)
{
    return &s_info;
}

const hid_outcome_t *hidapp_outcome(void)
{
    return s_has_outcome ? &s_outcome : NULL;
}

void hidapp_abort(void)
{
    s_abort = true;
}

static int by_name(const void *a, const void *b)
{
    return strcmp(((const script_t *)a)->name, ((const script_t *)b)->name);
}

static bool list_one(const char *name, uint32_t size, void *ctx)
{
    (void)ctx;
    if (s_count < HIDAPP_SCRIPTS_MAX) {
        (void)snprintf(s_scripts[s_count].name, HIDAPP_NAME_MAX, "%s", name);
        s_scripts[s_count].size = size;
        s_count++;
    }
    return true;
}

static stark_err_t list(void)
{
    s_count = 0u;
    STARK_CHECK_RET(stark_storage_list(STARK_DIR_SCRIPTS, list_one, NULL));
    qsort(s_scripts, s_count, sizeof s_scripts[0], by_name);
    return STARK_OK;
}

static stark_err_t load(void)
{
    if (s_selected >= s_count) {
        return STARK_ERR_INVALID_ARG;
    }
    const char *name = s_scripts[s_selected].name;
    uint32_t size = s_scripts[s_selected].size;
    uint32_t hash = HID_HASH_OFFSET;
    size_t total = 0u;
    if (size <= sizeof s_file) {
        stark_file_t *f = NULL;
        STARK_CHECK_RET(stark_storage_open(STARK_DIR_SCRIPTS, name, STARK_FILE_READ, &f));
        for (;;) {
            size_t got = 0u;
            size_t room = sizeof s_file - total;
            stark_err_t err =
                stark_storage_read(f, s_file + total, room < READ_CHUNK ? room : READ_CHUNK, &got);
            if (err != STARK_OK) {
                (void)stark_storage_close(f);
                return err;
            }
            if (got == 0u || room == 0u) {
                break;
            }
            hash = hid_record_hash(hash, s_file + total, got);
            total += got;
        }
        STARK_CHECK_RET(stark_storage_close(f));
    } else {
        total = size; /* refused by its size: never read */
    }
    STARK_CHECK_RET(stark_hid_load(s_file, total, &s_info));
    (void)snprintf(s_loaded, sizeof s_loaded, "%s", name);
    s_loaded_bytes = (uint32_t)total;
    s_loaded_hash = hash;
    return STARK_OK;
}

static bool should_abort(void *ctx)
{
    (void)ctx;
    return s_abort || stark_app_worker_should_stop();
}

static bool scan_name(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    uint32_t *highest = ctx;
    uint32_t v = hid_record_name_number(name);
    if (v > *highest) {
        *highest = v;
    }
    return true;
}

static stark_err_t read_back(const char *name, size_t *bytes, uint32_t *hash)
{
    stark_file_t *f = NULL;
    STARK_CHECK_RET(stark_storage_open(STARK_DIR_LOGS, name, STARK_FILE_READ, &f));
    char buf[READ_CHUNK];
    *bytes = 0u;
    *hash = HID_HASH_OFFSET;
    for (;;) {
        size_t got = 0u;
        stark_err_t err = stark_storage_read(f, buf, sizeof buf, &got);
        if (err != STARK_OK) {
            (void)stark_storage_close(f);
            return err;
        }
        if (got == 0u) {
            return stark_storage_close(f);
        }
        *bytes += got;
        *hash = hid_record_hash(*hash, buf, got);
    }
}

static stark_err_t save(void)
{
    if (!s_has_outcome || s_loaded[0] == '\0') {
        return STARK_ERR_STATE;
    }
    uint32_t highest = 0u;
    STARK_CHECK_RET(stark_storage_list(STARK_DIR_LOGS, scan_name, &highest));
    STARK_CHECK_RET(hid_record_name_next(highest, s_done.name, sizeof s_done.name));
    stark_file_t *f = NULL;
    STARK_CHECK_RET(stark_storage_open(STARK_DIR_LOGS, s_done.name, STARK_FILE_WRITE_ATOMIC, &f));
    const hid_record_src_t src = {s_loaded,    s_loaded_bytes, s_loaded_hash, s_info.lines,
                                  s_info.keys, s_info.hash,    s_outcome};
    char line[HID_RECORD_LINE];
    uint32_t cursor = 0u;
    size_t bytes = 0u;
    uint32_t hash = HID_HASH_OFFSET;
    for (;;) {
        size_t len = 0u;
        stark_err_t err = hid_record_line(&src, &cursor, line, sizeof line, &len);
        if (err == STARK_OK && len > 0u) {
            err = stark_storage_write(f, line, len);
        }
        if (err != STARK_OK) {
            stark_storage_discard(f);
            return err;
        }
        if (len == 0u) {
            break;
        }
        bytes += len;
        hash = hid_record_hash(hash, line, len);
    }
    STARK_CHECK_RET(stark_storage_close(f));
    s_done.bytes = bytes;
    s_done.hash = hash;
    size_t back_bytes = 0u;
    uint32_t back_hash = 0u;
    STARK_CHECK_RET(read_back(s_done.name, &back_bytes, &back_hash));
    s_done.mismatch = back_bytes != bytes || back_hash != hash;
    return s_done.mismatch ? STARK_ERR_IO : STARK_OK;
}

static void worker(void *ctx)
{
    (void)ctx;
    s_done.job = s_job;
    switch (s_job) {
        case HIDAPP_JOB_LIST:
            s_done.err = list();
            break;
        case HIDAPP_JOB_LOAD:
            s_done.err = load();
            break;
        case HIDAPP_JOB_ARM:
            s_done.err = stark_hid_arm();
            break;
        case HIDAPP_JOB_DISARM:
            stark_hid_disarm();
            s_done.err = STARK_OK;
            break;
        case HIDAPP_JOB_RUN:
            s_done.err = stark_hid_run(should_abort, NULL, &s_outcome);
            s_has_outcome = (s_done.err == STARK_OK);
            break;
        case HIDAPP_JOB_SAVE:
        default:
            s_done.err = save();
            break;
    }
    stark_event_t e = {.type = STARK_EVT_APP_REQUEST};
    e.app.id = STARK_APP_REQ_NOTIFY;
    e.app.arg = HIDAPP_NOTE_DONE;
    (void)stark_event_publish(&e);
}

bool hidapp_busy(void)
{
    return s_busy;
}

hidapp_job_t hidapp_job(void)
{
    return s_job;
}

stark_err_t hidapp_start(hidapp_job_t job)
{
    if (s_busy) {
        return STARK_ERR_BUSY;
    }
    s_job = job;
    s_abort = false;
    memset(&s_done, 0, sizeof s_done);
    stark_err_t err = stark_app_worker_start(worker, NULL);
    if (err == STARK_OK) {
        s_busy = true;
    }
    return err;
}

bool hidapp_event(const stark_event_t *e, hidapp_done_t *out)
{
    if (e->type != STARK_EVT_APP_REQUEST || e->app.id != STARK_APP_REQ_NOTIFY ||
        e->app.arg != HIDAPP_NOTE_DONE) {
        return false;
    }
    s_busy = false;
    *out = s_done;
    return true;
}

void hidapp_reset(void)
{
    s_busy = false;
    s_abort = false;
    memset(&s_done, 0, sizeof s_done);
    memset(&s_info, 0, sizeof s_info);
    memset(&s_outcome, 0, sizeof s_outcome);
    s_has_outcome = false;
    s_loaded[0] = '\0';
    s_count = 0u;
    s_selected = 0u;
}
