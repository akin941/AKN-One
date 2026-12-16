/*
 * wifi_files.c — the Wi-Fi/BLE app's card I/O (TASKS.md STARK-1008, ADR-0033,
 * docs/wifi-format.md): a confirmed save writes the survey as the next free
 * logs/wifi_NNNN.txt, atomically, line by line from the pure formatters (wifi_log,
 * ble_svc_line), then reads the file back and compares its length and FNV-1a hash
 * with what was written. Runs on the app worker; the card is never touched from the
 * UI task. Aggregate and header fields only (SECURITY_SCOPE §2), and nothing of the
 * file reaches the console: the log says the name, size and hash.
 *
 * NOTE: the UI task alone changes `s_busy`; the worker publishes one notification
 * when done, and its result is read after that notification (the event queue orders
 * them).
 */
#include <stdio.h>
#include <string.h>

#include "ble_svc.h"
#include "stark_app.h"
#include "stark_ble.h"
#include "stark_storage.h"
#include "stark_wifi.h"
#include "wifi_log.h"
#include "wifiapp.h"

#define READ_CHUNK 128

/* What the worker writes: a snapshot taken on the UI task when the save starts.
 * PSRAM (linker.lf): read by the worker outside any flash operation; the line it
 * writes is formatted into the worker's own (internal) stack first. */
static struct {
    wifi_survey_t survey;
    wifi_capture_t capture;
    ble_svc_t ble;
} s_snap;

static wifiapp_saved_t s_result;
static bool s_busy;

typedef struct {
    stark_file_t *f;
    size_t bytes;
    uint32_t hash;
} sink_t;

static stark_err_t put(sink_t *s, const char *line, size_t len)
{
    s->bytes += len;
    s->hash = wifi_log_hash(s->hash, line, len);
    return stark_storage_write(s->f, line, len);
}

static stark_err_t write_lines(sink_t *s)
{
    char line[WIFI_LOG_LINE > BLE_SVC_LINE ? WIFI_LOG_LINE : BLE_SVC_LINE];
    size_t len = 0;
    const wifi_log_src_t src = {.survey = &s_snap.survey, .capture = &s_snap.capture};
    uint32_t cursor = 0;
    for (;;) {
        STARK_CHECK_RET(wifi_log_line(&src, &cursor, line, sizeof line, &len));
        if (len == 0u) {
            break;
        }
        STARK_CHECK_RET(put(s, line, len));
    }
    cursor = 0;
    for (;;) {
        STARK_CHECK_RET(ble_svc_line(&s_snap.ble, &cursor, line, sizeof line, &len));
        if (len == 0u) {
            break;
        }
        STARK_CHECK_RET(put(s, line, len));
    }
    static const char k_end[] = "-- end --\n";
    return put(s, k_end, sizeof k_end - 1u);
}

static bool scan(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    uint32_t *highest = ctx;
    uint32_t n = wifi_log_name_number(name);
    if (n > *highest) {
        *highest = n;
    }
    return true;
}

/* Reads logs/<name> back: its length and FNV-1a hash. */
static stark_err_t read_back(const char *name, size_t *bytes, uint32_t *hash)
{
    stark_file_t *f = NULL;
    STARK_CHECK_RET(stark_storage_open(STARK_DIR_LOGS, name, STARK_FILE_READ, &f));
    char buf[READ_CHUNK];
    *bytes = 0;
    *hash = WIFI_LOG_HASH_INIT;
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
        *hash = wifi_log_hash(*hash, buf, got);
    }
}

static stark_err_t save(void)
{
    uint32_t highest = 0;
    STARK_CHECK_RET(stark_storage_list(STARK_DIR_LOGS, scan, &highest));
    STARK_CHECK_RET(wifi_log_name_next(highest, s_result.name, sizeof s_result.name));
    sink_t sink = {.f = NULL, .bytes = 0, .hash = WIFI_LOG_HASH_INIT};
    STARK_CHECK_RET(
        stark_storage_open(STARK_DIR_LOGS, s_result.name, STARK_FILE_WRITE_ATOMIC, &sink.f));
    stark_err_t err = write_lines(&sink);
    if (err != STARK_OK) {
        stark_storage_discard(sink.f);
        return err;
    }
    STARK_CHECK_RET(stark_storage_close(sink.f));
    s_result.bytes = sink.bytes;
    s_result.hash = sink.hash;
    size_t back_bytes = 0;
    uint32_t back_hash = 0;
    STARK_CHECK_RET(read_back(s_result.name, &back_bytes, &back_hash));
    s_result.mismatch = back_bytes != sink.bytes || back_hash != sink.hash;
    return s_result.mismatch ? STARK_ERR_IO : STARK_OK;
}

static void save_worker(void *ctx)
{
    (void)ctx;
    s_result.err = save();
    stark_event_t e = {.type = STARK_EVT_APP_REQUEST};
    e.app.id = STARK_APP_REQ_NOTIFY;
    e.app.arg = WIFIAPP_NOTE_SAVED;
    (void)stark_event_publish(&e);
}

bool wifiapp_save_busy(void)
{
    return s_busy;
}

stark_err_t wifiapp_save_start(void)
{
    if (s_busy) {
        return STARK_ERR_BUSY;
    }
    stark_wifi_survey_copy(&s_snap.survey);
    stark_wifi_capture_copy(&s_snap.capture);
    stark_ble_devices_copy(&s_snap.ble);
    memset(&s_result, 0, sizeof s_result);
    stark_err_t err = stark_app_worker_start(save_worker, NULL);
    if (err == STARK_OK) {
        s_busy = true;
    }
    return err;
}

bool wifiapp_save_event(const stark_event_t *e, wifiapp_saved_t *out)
{
    if (e->type != STARK_EVT_APP_REQUEST || e->app.id != STARK_APP_REQ_NOTIFY ||
        e->app.arg != WIFIAPP_NOTE_SAVED) {
        return false;
    }
    s_busy = false;
    *out = s_result;
    return true;
}

void wifiapp_save_reset(void)
{
    s_busy = false;
    memset(&s_result, 0, sizeof s_result);
}
