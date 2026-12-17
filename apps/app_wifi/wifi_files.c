/*
 * wifi_files.c — the Wi-Fi/BLE app's card I/O (TASKS.md AKN-1008, ADR-0033,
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
#include "akn_app.h"
#include "akn_ble.h"
#include "akn_storage.h"
#include "akn_wifi.h"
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
    akn_file_t *f;
    size_t bytes;
    uint32_t hash;
} sink_t;

static akn_err_t put(sink_t *s, const char *line, size_t len)
{
    s->bytes += len;
    s->hash = wifi_log_hash(s->hash, line, len);
    return akn_storage_write(s->f, line, len);
}

static akn_err_t write_lines(sink_t *s)
{
    char line[WIFI_LOG_LINE > BLE_SVC_LINE ? WIFI_LOG_LINE : BLE_SVC_LINE];
    size_t len = 0;
    const wifi_log_src_t src = {.survey = &s_snap.survey, .capture = &s_snap.capture};
    uint32_t cursor = 0;
    for (;;) {
        AKN_CHECK_RET(wifi_log_line(&src, &cursor, line, sizeof line, &len));
        if (len == 0u) {
            break;
        }
        AKN_CHECK_RET(put(s, line, len));
    }
    cursor = 0;
    for (;;) {
        AKN_CHECK_RET(ble_svc_line(&s_snap.ble, &cursor, line, sizeof line, &len));
        if (len == 0u) {
            break;
        }
        AKN_CHECK_RET(put(s, line, len));
    }
    static const char k_end[] = "-- end --\n";
    return put(s, k_end, sizeof k_end - 1u);
}

/* The survey parsed back from the card: compared field for field with the snapshot. */
static wifi_survey_t s_parsed;

static bool same_u64(uint64_t a, uint64_t b) { return a == b; }

static bool survey_readback_matches(const wifi_survey_t *want, const wifi_survey_t *got)
{
    if (want->cur_channel != got->cur_channel || want->ap_count != got->ap_count ||
        want->bssid_count != got->bssid_count) {
        return false;
    }
    for (size_t i = 0; i < WIFI_SURVEY_CHANNELS; i++) {
        const wifi_chan_stat_t *a = &want->chan[i];
        const wifi_chan_stat_t *b = &got->chan[i];
        if (a->frames != b->frames || (a->frames > 0u &&
            (a->rssi_min != b->rssi_min || a->rssi_max != b->rssi_max ||
             a->rssi_last != b->rssi_last))) {
            return false;
        }
    }
    for (uint16_t i = 0; i < want->bssid_count; i++) {
        if (memcmp(want->bssids[i], got->bssids[i], 6) != 0) {
            return false;
        }
    }
    for (uint16_t i = 0; i < want->ap_count; i++) {
        const wifi_ap_t *a = &want->aps[i];
        const wifi_ap_t *b = &got->aps[i];
        if (memcmp(a->bssid, b->bssid, 6) != 0 || a->ssid_len != b->ssid_len ||
            a->channel != b->channel || a->band != b->band || a->phy != b->phy ||
            a->frames != b->frames || a->rssi_min != b->rssi_min ||
            a->rssi_max != b->rssi_max || a->rssi_last != b->rssi_last ||
            !same_u64(a->first_seen_us, b->first_seen_us) ||
            !same_u64(a->last_seen_us, b->last_seen_us)) {
            return false;
        }
        if (a->ssid_len > 0u && memcmp(a->ssid, b->ssid, a->ssid_len) != 0) {
            return false;
        }
        const sec_audit_t *sa = &a->sec;
        const sec_audit_t *sb = &b->sec;
        if (sa->has_rsn != sb->has_rsn || sa->has_wpa != sb->has_wpa ||
            sa->open != sb->open || sa->wep != sb->wep || sa->privacy != sb->privacy ||
            sa->group_cipher != sb->group_cipher ||
            sa->pairwise_ciphers != sb->pairwise_ciphers || sa->akms != sb->akms ||
            sa->pmf_capable != sb->pmf_capable || sa->pmf_required != sb->pmf_required ||
            sa->wps_present != sb->wps_present || sa->wps_enabled != sb->wps_enabled ||
            sa->wps_locked != sb->wps_locked || sa->wps_configured != sb->wps_configured ||
            sa->wps_version != sb->wps_version || sa->rsn_malformed != sb->rsn_malformed ||
            sa->wpa_malformed != sb->wpa_malformed ||
            sa->wps_malformed != sb->wps_malformed ||
            sa->ies_malformed != sb->ies_malformed) {
            return false;
        }
    }
    return true;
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

/* Reads logs/<name> back: its length, FNV-1a hash and the survey parsed from
 * its lines (AKN-0005: the saved survey is read back and compared field for
 * field with the snapshot). */
static akn_err_t read_back(const char *name, size_t *bytes, uint32_t *hash, bool *parsed_ok)
{
    akn_file_t *f = NULL;
    AKN_CHECK_RET(akn_storage_open(AKN_DIR_LOGS, name, AKN_FILE_READ, &f));
    char buf[READ_CHUNK];
    char line[WIFI_LOG_LINE];
    size_t line_len = 0;
    bool overflow = false;
    survey_init(&s_parsed);
    *bytes = 0;
    *hash = WIFI_LOG_HASH_INIT;
    *parsed_ok = false;
    for (;;) {
        size_t got = 0;
        akn_err_t err = akn_storage_read(f, buf, sizeof buf, &got);
        if (err != AKN_OK) {
            (void)akn_storage_close(f);
            return err;
        }
        if (got == 0u) {
            if (line_len > 0u) {
                (void)akn_storage_close(f);
                return AKN_ERR_INVALID_ARG; /* file does not end with a line break */
            }
            err = akn_storage_close(f);
            if (err != AKN_OK) {
                return err;
            }
            *parsed_ok = survey_readback_matches(&s_snap.survey, &s_parsed);
            return AKN_OK;
        }
        *bytes += got;
        *hash = wifi_log_hash(*hash, buf, got);
        for (size_t i = 0; i < got; i++) {
            if (buf[i] == '\n') {
                if (overflow) {
                    (void)akn_storage_close(f);
                    return AKN_ERR_INVALID_ARG;
                }
                line[line_len] = '\0';
                err = wifi_log_parse_line(&s_parsed, line);
                if (err != AKN_OK) {
                    (void)akn_storage_close(f);
                    return err;
                }
                line_len = 0;
                overflow = false;
            } else if (line_len + 1u < sizeof line) {
                line[line_len++] = buf[i];
            } else {
                overflow = true;
            }
        }
    }
}

static akn_err_t save(void)
{
    uint32_t highest = 0;
    AKN_CHECK_RET(akn_storage_list(AKN_DIR_LOGS, scan, &highest));
    AKN_CHECK_RET(wifi_log_name_next(highest, s_result.name, sizeof s_result.name));
    sink_t sink = {.f = NULL, .bytes = 0, .hash = WIFI_LOG_HASH_INIT};
    AKN_CHECK_RET(
        akn_storage_open(AKN_DIR_LOGS, s_result.name, AKN_FILE_WRITE_ATOMIC, &sink.f));
    akn_err_t err = write_lines(&sink);
    if (err != AKN_OK) {
        akn_storage_discard(sink.f);
        return err;
    }
    AKN_CHECK_RET(akn_storage_close(sink.f));
    s_result.bytes = sink.bytes;
    s_result.hash = sink.hash;
    size_t back_bytes = 0;
    uint32_t back_hash = 0;
    bool parsed_ok = false;
    AKN_CHECK_RET(read_back(s_result.name, &back_bytes, &back_hash, &parsed_ok));
    s_result.mismatch = back_bytes != sink.bytes || back_hash != sink.hash || !parsed_ok;
    return s_result.mismatch ? AKN_ERR_IO : AKN_OK;
}

static void save_worker(void *ctx)
{
    (void)ctx;
    s_result.err = save();
    akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
    e.app.id = AKN_APP_REQ_NOTIFY;
    e.app.arg = WIFIAPP_NOTE_SAVED;
    (void)akn_event_publish(&e);
}

bool wifiapp_save_busy(void)
{
    return s_busy;
}

akn_err_t wifiapp_save_start(void)
{
    if (s_busy) {
        return AKN_ERR_BUSY;
    }
    akn_wifi_survey_copy(&s_snap.survey);
    akn_wifi_capture_copy(&s_snap.capture);
    akn_ble_devices_copy(&s_snap.ble);
    memset(&s_result, 0, sizeof s_result);
    akn_err_t err = akn_app_worker_start(save_worker, NULL);
    if (err == AKN_OK) {
        s_busy = true;
    }
    return err;
}

bool wifiapp_save_event(const akn_event_t *e, wifiapp_saved_t *out)
{
    if (e->type != AKN_EVT_APP_REQUEST || e->app.id != AKN_APP_REQ_NOTIFY ||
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
