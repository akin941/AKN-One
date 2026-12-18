/*
 * pmkid_store.c — hashcat 22000 + PCAP export with read-back validation for
 * the Wi-Fi PMKID / handshake capture app (pmkid_store.h, TASKS.md
 * AKN-0009, ADR-0060). Uses the pure pcap_writer core and the storage API.
 */
#include "pmkid_store.h"

#include <stdatomic.h>
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "akn_app.h"
#include "akn_log.h"
#include "akn_storage.h"
#include "pcap_writer.h"
#include "wpa22000.h"

static pmkid_export_job_t s_job; /* PSRAM via linker.lf */
static atomic_bool s_active;
static atomic_uint s_submitted;
static atomic_uint s_saved;
static atomic_uint s_failed;
static atomic_int s_last_err;
static bool s_last_handshake;
static char s_last_name[PMKID_STORE_FILE_MAX + 1u];
static char s_last_pcap[PMKID_STORE_FILE_MAX + 1u];

void pmkid_store_name_scan(const char *name, uint32_t *highest)
{
    if (name == NULL || highest == NULL) {
        return;
    }
    size_t len = strlen(name);
    if (len < 2u || len > PMKID_STORE_FILE_MAX) {
        return;
    }
    size_t base_len = 0u;
    if (len > 6u && strcmp(name + len - 6u, ".22000") == 0) {
        base_len = len - 6u;
    } else if (len > 5u && strcmp(name + len - 5u, ".pcap") == 0) {
        base_len = len - 5u;
    } else {
        return;
    }
    size_t marker = 0u;
    size_t mlen = 0u;
    bool found = false;
    for (size_t i = 0u; i + 1u < base_len; i++) {
        if (i + 7u <= base_len && memcmp(name + i, "_pmkid_", 7u) == 0) {
            marker = i;
            mlen = 7u;
            found = true;
        } else if (i + 4u <= base_len && memcmp(name + i, "_hs_", 4u) == 0) {
            marker = i;
            mlen = 4u;
            found = true;
        }
    }
    if (!found || base_len != marker + mlen + 4u) {
        return;
    }
    uint32_t value = 0u;
    for (size_t i = marker + mlen; i < base_len; i++) {
        char c = name[i];
        if (c < '0' || c > '9') {
            return;
        }
        value = value * 10u + (uint32_t)(c - '0');
    }
    if (value > *highest) {
        *highest = value;
    }
}

static bool safe_char(uint8_t c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') ||
           c == '-' || c == '_';
}

akn_err_t pmkid_store_build_name(const uint8_t *ssid, uint8_t ssid_len, const uint8_t bssid[6],
                                 bool handshake, uint32_t index, bool pcap, char *out,
                                 size_t cap)
{
    if (out == NULL || cap == 0u || bssid == NULL || ssid_len > 32u ||
        (ssid_len > 0u && ssid == NULL)) {
        return AKN_ERR_INVALID_ARG;
    }
    out[0] = '\0';
    if (index < 1u || index > 9999u) {
        return AKN_ERR_NO_SPACE;
    }
    char tok[9];
    size_t n = 0u;
    for (uint8_t i = 0u; i < ssid_len && n < 8u; i++) {
        tok[n++] = safe_char(ssid[i]) ? (char)ssid[i] : '_';
    }
    if (n == 0u) {
        tok[n++] = 'a';
        tok[n++] = 'p';
    }
    tok[n] = '\0';
    int wrote = snprintf(out, cap, "%s_%02x%02x_%s_%04lu.%s", tok, (unsigned)bssid[4],
                         (unsigned)bssid[5], handshake ? "hs" : "pmkid", (unsigned long)index,
                         pcap ? "pcap" : "22000");
    if (wrote < 0 || (size_t)wrote >= cap || (size_t)wrote > PMKID_STORE_NAME_MAX) {
        out[0] = '\0';
        return AKN_ERR_NO_SPACE;
    }
    return AKN_OK;
}

void pmkid_store_reset(void)
{
    atomic_store_explicit(&s_active, false, memory_order_relaxed);
    atomic_store_explicit(&s_submitted, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_saved, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_failed, 0u, memory_order_relaxed);
    atomic_store_explicit(&s_last_err, (int)AKN_OK, memory_order_relaxed);
    s_last_handshake = false;
    s_last_name[0] = '\0';
    s_last_pcap[0] = '\0';
}

akn_err_t pmkid_store_submit(const pmkid_export_job_t *job)
{
    if (job == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (atomic_load_explicit(&s_active, memory_order_acquire)) {
        return AKN_ERR_BUSY;
    }
    if (job->frame_count > PMKID_STORE_PCAP_FRAMES ||
        job->ssid_len > 32u || job->eapol_len > EAPOL_MAX_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    s_job = *job;
    (void)atomic_fetch_add_explicit(&s_submitted, 1u, memory_order_relaxed);
    return AKN_OK;
}

bool pmkid_store_worker_active(void)
{
    return atomic_load_explicit(&s_active, memory_order_acquire);
}

void pmkid_store_stats(pmkid_store_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->submitted = atomic_load_explicit(&s_submitted, memory_order_relaxed);
    out->saved = atomic_load_explicit(&s_saved, memory_order_relaxed);
    out->failed = atomic_load_explicit(&s_failed, memory_order_relaxed);
    out->last_err = (akn_err_t)atomic_load_explicit(&s_last_err, memory_order_relaxed);
    out->last_handshake = s_last_handshake;
    (void)snprintf(out->last_name, sizeof out->last_name, "%s", s_last_name);
    (void)snprintf(out->last_pcap, sizeof out->last_pcap, "%s", s_last_pcap);
}

static bool scan_highest(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    pmkid_store_name_scan(name, (uint32_t *)ctx);
    return true;
}

static akn_err_t read_exact(akn_file_t *f, uint8_t *buf, size_t len)
{
    size_t got_total = 0u;
    while (got_total < len) {
        size_t got = 0u;
        akn_err_t err = akn_storage_read(f, buf + got_total, len - got_total, &got);
        if (err != AKN_OK) {
            return err;
        }
        if (got == 0u) {
            return AKN_ERR_IO;
        }
        got_total += got;
    }
    return AKN_OK;
}

static uint32_t rd_le32(const uint8_t *p)
{
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
           ((uint32_t)p[3] << 24);
}

typedef struct {
    akn_file_t *f;
    akn_err_t err;
} file_sink_t;

static akn_err_t file_sink(const uint8_t *data, size_t len, void *ctx)
{
    file_sink_t *s = ctx;
    if (s->err != AKN_OK) {
        return s->err;
    }
    s->err = akn_storage_write(s->f, data, len);
    return s->err;
}

static akn_err_t validate_22000(const char *name, const pmkid_export_job_t *job)
{
    akn_file_t *f = NULL;
    akn_err_t err = akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_READ, &f);
    if (err != AKN_OK) {
        return err;
    }
    static EXT_RAM_BSS_ATTR char line[WPA22000_LINE_MAX + 1u];
    size_t got = 0u;
    err = akn_storage_read(f, line, WPA22000_LINE_MAX, &got);
    if (err == AKN_OK) {
        size_t extra = 0u;
        char dummy = 0;
        akn_err_t r2 = akn_storage_read(f, &dummy, 1u, &extra);
        if (r2 != AKN_OK) {
            err = r2;
        } else if (extra != 0u) {
            err = AKN_ERR_IO; /* longer than one line */
        }
    }
    (void)akn_storage_close(f);
    if (err != AKN_OK) {
        return err;
    }
    wpa22000_record_t rec;
    if (wpa22000_parse_line(line, got, &rec) != AKN_OK) {
        return AKN_ERR_IO;
    }
    if ((rec.kind == WPA22000_KIND_EAPOL) != job->handshake) {
        return AKN_ERR_IO;
    }
    if (memcmp(rec.pmkid_or_mic, job->pmkid_or_mic, 16u) != 0 ||
        memcmp(rec.ap, job->bssid, 6u) != 0 || memcmp(rec.sta, job->sta, 6u) != 0 ||
        rec.ssid_len != job->ssid_len ||
        (job->ssid_len > 0u && memcmp(rec.ssid, job->ssid, job->ssid_len) != 0)) {
        return AKN_ERR_IO;
    }
    if (job->handshake) {
        if (memcmp(rec.anonce, job->anonce, EAPOL_NONCE_LEN) != 0 ||
            rec.message_pair != job->message_pair || rec.eapol_len != job->eapol_len ||
            memcmp(rec.eapol, job->eapol, job->eapol_len) != 0) {
            return AKN_ERR_IO;
        }
    }
    return AKN_OK;
}

static akn_err_t validate_pcap(const char *name, const pmkid_export_job_t *job)
{
    akn_file_t *f = NULL;
    akn_err_t err = akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_READ, &f);
    if (err != AKN_OK) {
        return err;
    }
    uint8_t gh[PCAP_GLOBAL_HEADER_LEN];
    err = read_exact(f, gh, sizeof gh);
    if (err == AKN_OK) {
        if (gh[0] != 0xD4u || gh[1] != 0xC3u || gh[2] != 0xB2u || gh[3] != 0xA1u ||
            gh[4] != 0x02u || gh[5] != 0x00u || gh[6] != 0x04u || gh[7] != 0x00u ||
            rd_le32(gh + 16u) != PCAP_SNAPLEN ||
            rd_le32(gh + 20u) != PCAP_LINKTYPE_IEEE802_11) {
            err = AKN_ERR_IO;
        }
    }
    for (uint8_t i = 0u; i < job->frame_count && err == AKN_OK; i++) {
        uint8_t ph[PCAP_PACKET_HEADER_LEN];
        err = read_exact(f, ph, sizeof ph);
        if (err != AKN_OK) {
            break;
        }
        uint32_t incl = rd_le32(ph + 8u);
        uint32_t orig = rd_le32(ph + 12u);
        if (incl != (uint32_t)job->frames[i].len || orig != (uint32_t)job->frames[i].wire_len) {
            err = AKN_ERR_IO;
            break;
        }
        uint8_t skip[64];
        uint32_t left = incl;
        while (left > 0u && err == AKN_OK) {
            uint32_t chunk = left > sizeof skip ? (uint32_t)sizeof skip : left;
            err = read_exact(f, skip, chunk);
            left -= chunk;
        }
    }
    if (err == AKN_OK) {
        uint8_t extra = 0u;
        size_t got = 0u;
        err = akn_storage_read(f, &extra, 1u, &got);
        if (err == AKN_OK && got != 0u) {
            err = AKN_ERR_IO;
        }
    }
    (void)akn_storage_close(f);
    return err;
}

static akn_err_t write_all(const pmkid_export_job_t *job)
{
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        return (state == AKN_STORAGE_EXPORTED) ? AKN_ERR_BUSY : AKN_ERR_STATE;
    }
    uint32_t highest = 0u;
    akn_err_t err = akn_storage_list(AKN_DIR_CAPTURES, scan_highest, &highest);
    if (err != AKN_OK) {
        return err;
    }
    uint32_t index = highest + 1u;
    char name22000[PMKID_STORE_FILE_MAX + 1u];
    char namepcap[PMKID_STORE_FILE_MAX + 1u];
    err = pmkid_store_build_name(job->ssid, job->ssid_len, job->bssid, job->handshake, index,
                                 false, name22000, sizeof name22000);
    if (err != AKN_OK) {
        return err;
    }
    err = pmkid_store_build_name(job->ssid, job->ssid_len, job->bssid, job->handshake, index,
                                 true, namepcap, sizeof namepcap);
    if (err != AKN_OK) {
        return err;
    }

    static EXT_RAM_BSS_ATTR char line[WPA22000_LINE_MAX];
    size_t line_len = 0u;
    if (job->handshake) {
        err = wpa22000_format_eapol(job->pmkid_or_mic, job->bssid, job->sta, job->ssid,
                                    job->ssid_len, job->anonce, job->eapol, job->eapol_len,
                                    job->message_pair, line, sizeof line, &line_len);
    } else {
        err = wpa22000_format_pmkid(job->pmkid_or_mic, job->bssid, job->sta, job->ssid,
                                    job->ssid_len, line, sizeof line, &line_len);
    }
    if (err != AKN_OK) {
        return err;
    }
    if (line_len + 1u >= sizeof line) {
        return AKN_ERR_NO_SPACE;
    }
    line[line_len++] = '\n';

    akn_file_t *f = NULL;
    err = akn_storage_open(AKN_DIR_CAPTURES, name22000, AKN_FILE_WRITE_ATOMIC, &f);
    if (err != AKN_OK) {
        return err;
    }
    err = akn_storage_write(f, line, line_len);
    if (err != AKN_OK) {
        akn_storage_discard(f);
        return err;
    }
    err = akn_storage_close(f);
    if (err != AKN_OK) {
        return err;
    }
    err = validate_22000(name22000, job);
    if (err != AKN_OK) {
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name22000);
        return err;
    }

    err = akn_storage_open(AKN_DIR_CAPTURES, namepcap, AKN_FILE_WRITE_ATOMIC, &f);
    if (err != AKN_OK) {
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name22000);
        return err;
    }
    file_sink_t sink = {.f = f, .err = AKN_OK};
    err = pcap_write_global_header(file_sink, &sink);
    if (err == AKN_OK) {
        err = sink.err;
    }
    for (uint8_t i = 0u; i < job->frame_count && err == AKN_OK; i++) {
        err = pcap_write_packet(&job->frames[i], file_sink, &sink);
        if (err == AKN_OK) {
            err = sink.err;
        }
    }
    if (err != AKN_OK) {
        akn_storage_discard(f);
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name22000);
        return err;
    }
    err = akn_storage_close(f);
    if (err != AKN_OK) {
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name22000);
        return err;
    }
    err = validate_pcap(namepcap, job);
    if (err != AKN_OK) {
        (void)akn_storage_remove(AKN_DIR_CAPTURES, namepcap);
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name22000);
        return err;
    }

    (void)snprintf(s_last_name, sizeof s_last_name, "%s", name22000);
    (void)snprintf(s_last_pcap, sizeof s_last_pcap, "%s", namepcap);
    s_last_handshake = job->handshake;
    return AKN_OK;
}

void pmkid_store_worker(void *ctx)
{
    (void)ctx;
    atomic_store_explicit(&s_active, true, memory_order_release);
    akn_err_t err = write_all(&s_job);
    if (err == AKN_OK) {
        (void)atomic_fetch_add_explicit(&s_saved, 1u, memory_order_relaxed);
        AKN_LOGI("pmkid", "saved type=%s read back match", s_job.handshake ? "hs" : "pmkid");
    } else {
        (void)atomic_fetch_add_explicit(&s_failed, 1u, memory_order_relaxed);
        atomic_store_explicit(&s_last_err, (int)err, memory_order_relaxed);
        AKN_LOGW("pmkid", "save failed: %s", akn_err_str(err));
    }
    atomic_store_explicit(&s_active, false, memory_order_release);
}
