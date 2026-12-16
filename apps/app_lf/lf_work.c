/*
 * lf_work.c — the RFID/1-Wire app's worker (TASKS.md STARK-1106, ADR-0034/0035): one job at a
 * time on the app worker — a tag read (stark_lf_read), a 1-Wire scan (stark_lf_ow_scan) or the
 * save of the last read and scan to the next free logs/lf_NNNN.txt, written atomically from the
 * pure formatter (lf_log) and read back with its length and FNV-1a hash compared. Nothing of a
 * tag or a ROM code reaches the console.
 *
 * NOTE: the UI task alone changes `s_busy`; the worker publishes one notification when done, and
 * its results are read after that notification (the event queue orders them).
 */
#include <stdio.h>
#include <string.h>

#include "lf_log.h"
#include "lfapp.h"
#include "stark_app.h"
#include "stark_lf.h"
#include "stark_storage.h"

#define READ_CHUNK 128

static lf_tag_t s_tag;
static lf_ow_dev_t s_devs[LFAPP_DEVS_MAX];
static size_t s_ndev;
static bool s_scanned;
static lfapp_done_t s_done;
static bool s_busy;
static lfapp_job_t s_job;

const lf_tag_t *lfapp_tag(void)
{
    return &s_tag;
}

const lf_ow_dev_t *lfapp_devs(size_t *n, bool *scanned)
{
    *n = s_ndev;
    *scanned = s_scanned;
    return s_devs;
}

static bool scan_name(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    uint32_t *highest = ctx;
    uint32_t v = lf_log_name_number(name);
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
    *bytes = 0;
    *hash = LF_LOG_HASH_INIT;
    for (;;) {
        size_t got = 0;
        stark_err_t err = stark_storage_read(f, buf, sizeof buf, &got);
        if (err != STARK_OK) {
            (void)stark_storage_close(f);
            return err;
        }
        if (got == 0u) {
            return stark_storage_close(f);
        }
        *bytes += got;
        *hash = lf_log_hash(*hash, buf, got);
    }
}

static stark_err_t save(void)
{
    uint32_t highest = 0;
    STARK_CHECK_RET(stark_storage_list(STARK_DIR_LOGS, scan_name, &highest));
    STARK_CHECK_RET(lf_log_name_next(highest, s_done.name, sizeof s_done.name));
    stark_file_t *f = NULL;
    STARK_CHECK_RET(stark_storage_open(STARK_DIR_LOGS, s_done.name, STARK_FILE_WRITE_ATOMIC, &f));
    const lf_log_src_t src = {&s_tag, s_devs, s_ndev, s_scanned ? 1 : 0};
    char line[LF_LOG_LINE];
    uint32_t cursor = 0;
    size_t bytes = 0;
    uint32_t hash = LF_LOG_HASH_INIT;
    for (;;) {
        size_t len = 0;
        stark_err_t err = lf_log_line(&src, &cursor, line, sizeof line, &len);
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
        hash = lf_log_hash(hash, line, len);
    }
    STARK_CHECK_RET(stark_storage_close(f));
    s_done.bytes = bytes;
    s_done.hash = hash;
    size_t back_bytes = 0;
    uint32_t back_hash = 0;
    STARK_CHECK_RET(read_back(s_done.name, &back_bytes, &back_hash));
    s_done.mismatch = back_bytes != bytes || back_hash != hash;
    return s_done.mismatch ? STARK_ERR_IO : STARK_OK;
}

static void worker(void *ctx)
{
    (void)ctx;
    s_done.job = s_job;
    if (s_job == LFAPP_JOB_READ) {
        s_done.err = stark_lf_read(LFAPP_READ_MS, &s_tag);
        if (s_done.err != STARK_OK) {
            s_tag.kind = LF_TAG_NONE;
        }
    } else if (s_job == LFAPP_JOB_SCAN) {
        s_done.err = stark_lf_ow_scan(s_devs, LFAPP_DEVS_MAX, &s_ndev);
        s_scanned = s_done.err == STARK_OK || s_ndev > 0u;
    } else {
        s_done.err = save();
    }
    stark_event_t e = {.type = STARK_EVT_APP_REQUEST};
    e.app.id = STARK_APP_REQ_NOTIFY;
    e.app.arg = LFAPP_NOTE_DONE;
    (void)stark_event_publish(&e);
}

bool lfapp_busy(void)
{
    return s_busy;
}

stark_err_t lfapp_start(lfapp_job_t job)
{
    if (s_busy) {
        return STARK_ERR_BUSY;
    }
    s_job = job;
    memset(&s_done, 0, sizeof s_done);
    stark_err_t err = stark_app_worker_start(worker, NULL);
    if (err == STARK_OK) {
        s_busy = true;
    }
    return err;
}

bool lfapp_event(const stark_event_t *e, lfapp_done_t *out)
{
    if (e->type != STARK_EVT_APP_REQUEST || e->app.id != STARK_APP_REQ_NOTIFY ||
        e->app.arg != LFAPP_NOTE_DONE) {
        return false;
    }
    s_busy = false;
    *out = s_done;
    return true;
}

void lfapp_reset(void)
{
    s_busy = false;
    memset(&s_done, 0, sizeof s_done);
    memset(&s_tag, 0, sizeof s_tag);
    memset(s_devs, 0, sizeof s_devs);
    s_ndev = 0;
    s_scanned = false;
}
