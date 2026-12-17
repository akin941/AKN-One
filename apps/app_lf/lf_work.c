/*
 * lf_work.c — the RFID/1-Wire app's worker (TASKS.md AKN-1106, ADR-0034/0035): one job at a
 * time on the app worker — a tag read (akn_lf_read), a 1-Wire scan (akn_lf_ow_scan) or the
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
#include "akn_app.h"
#include "akn_lf.h"
#include "akn_storage.h"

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

static akn_err_t read_back(const char *name, size_t *bytes, uint32_t *hash)
{
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_LOGS, name, AKN_FILE_READ, &f));
    char buf[READ_CHUNK];
    *bytes = 0;
    *hash = LF_LOG_HASH_INIT;
    for (;;) {
        size_t got = 0;
        akn_err_t err = akn_storage_read(f, buf, sizeof buf, &got);
        if (err != AKN_OK) {
            (void)akn_storage_close(f);
            return err;
        }
        if (got == 0u) {
            return akn_storage_close(f);
        }
        *bytes += got;
        *hash = lf_log_hash(*hash, buf, got);
    }
}

static akn_err_t save(void)
{
    uint32_t highest = 0;
    AKN_CHECK_RET(akn_storage_list(AKN_DIR_LOGS, scan_name, &highest));
    AKN_CHECK_RET(lf_log_name_next(highest, s_done.name, sizeof s_done.name));
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_LOGS, s_done.name, AKN_FILE_WRITE_ATOMIC, &f));
    const lf_log_src_t src = {&s_tag, s_devs, s_ndev, s_scanned ? 1 : 0};
    char line[LF_LOG_LINE];
    uint32_t cursor = 0;
    size_t bytes = 0;
    uint32_t hash = LF_LOG_HASH_INIT;
    for (;;) {
        size_t len = 0;
        akn_err_t err = lf_log_line(&src, &cursor, line, sizeof line, &len);
        if (err == AKN_OK && len > 0u) {
            err = akn_storage_write(f, line, len);
        }
        if (err != AKN_OK) {
            akn_storage_discard(f);
            return err;
        }
        if (len == 0u) {
            break;
        }
        bytes += len;
        hash = lf_log_hash(hash, line, len);
    }
    AKN_CHECK_RET(akn_storage_close(f));
    s_done.bytes = bytes;
    s_done.hash = hash;
    size_t back_bytes = 0;
    uint32_t back_hash = 0;
    AKN_CHECK_RET(read_back(s_done.name, &back_bytes, &back_hash));
    s_done.mismatch = back_bytes != bytes || back_hash != hash;
    return s_done.mismatch ? AKN_ERR_IO : AKN_OK;
}

static void worker(void *ctx)
{
    (void)ctx;
    s_done.job = s_job;
    if (s_job == LFAPP_JOB_READ) {
        s_done.err = akn_lf_read(LFAPP_READ_MS, &s_tag);
        if (s_done.err != AKN_OK) {
            s_tag.kind = LF_TAG_NONE;
        }
    } else if (s_job == LFAPP_JOB_SCAN) {
        s_done.err = akn_lf_ow_scan(s_devs, LFAPP_DEVS_MAX, &s_ndev);
        s_scanned = s_done.err == AKN_OK || s_ndev > 0u;
    } else {
        s_done.err = save();
    }
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_NOTIFY;
    e.app.arg = LFAPP_NOTE_DONE;
    (void)akn_event_publish(&e);
}

bool lfapp_busy(void)
{
    return s_busy;
}

akn_err_t lfapp_start(lfapp_job_t job)
{
    if (s_busy) {
        return AKN_ERR_BUSY;
    }
    s_job = job;
    memset(&s_done, 0, sizeof s_done);
    akn_err_t err = akn_app_worker_start(worker, NULL);
    if (err == AKN_OK) {
        s_busy = true;
    }
    return err;
}

bool lfapp_event(const akn_event_t *e, lfapp_done_t *out)
{
    if (e->type != AKN_EVT_APP_REQUEST || e->app.id != AKN_APP_REQ_NOTIFY ||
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
