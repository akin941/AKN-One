/*
 * wps_store.c — captures/wps_result_NNNN.txt writer with byte-exact read-back
 * validation (TASKS.md AKN-0034, ADR-0082). Contains PIN/SSID/PSK: the file
 * is an explicitly confirmed authorised test record; nothing here logs.
 */
#include "wps_store.h"

#include <stdio.h>
#include <string.h>

#include "akn_storage.h"

static const char k_prefix[] = "wps_result_";
static const char k_suffix[] = ".txt";
#define PREFIX_LEN (sizeof(k_prefix) - 1u)
#define SUFFIX_LEN (sizeof(k_suffix) - 1u)
#define RECORD_MAX 384u

bool wps_store_parse_name(const char *name, uint32_t *index)
{
    if (name == NULL || index == NULL) {
        return false;
    }
    size_t len = strlen(name);
    if (len != PREFIX_LEN + 4u + SUFFIX_LEN) {
        return false;
    }
    if (memcmp(name, k_prefix, PREFIX_LEN) != 0 ||
        memcmp(name + PREFIX_LEN + 4u, k_suffix, SUFFIX_LEN) != 0) {
        return false;
    }
    uint32_t v = 0u;
    for (size_t i = 0u; i < 4u; i++) {
        char c = name[PREFIX_LEN + i];
        if (c < '0' || c > '9') {
            return false;
        }
        v = v * 10u + (uint32_t)(c - '0');
    }
    if (v < 1u || v > 9999u) {
        return false;
    }
    *index = v;
    return true;
}

static bool scan_highest(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    uint32_t idx = 0u;
    uint32_t *highest = ctx;
    if (wps_store_parse_name(name, &idx) && idx > *highest) {
        *highest = idx;
    }
    return true;
}

static void sanitize_ascii(const char *in, char *out, size_t n)
{
    if (n == 0u) {
        return;
    }
    size_t o = 0u;
    for (size_t i = 0u; in[i] != '\0' && o + 1u < n; i++) {
        unsigned char c = (unsigned char)in[i];
        out[o++] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '.';
    }
    out[o] = '\0';
}

static size_t build_record(const wps_store_result_t *r, char *buf, size_t cap)
{
    char ssid[33];
    char psk[65];
    sanitize_ascii(r->ssid, ssid, sizeof ssid);
    sanitize_ascii(r->psk, psk, sizeof psk);
    int n = snprintf(buf, cap,
                     "akn-wps-result 1\n"
                     "pin=%s\n"
                     "ssid=%s\n"
                     "psk=%s\n"
                     "bssid=%02x:%02x:%02x:%02x:%02x:%02x\n"
                     "channel=%u\n"
                     "mode=%s\n"
                     "auth=0x%04x\n"
                     "encr=0x%04x\n"
                     "attempts=%lu\n"
                     "note=authorised-test-record\n",
                     r->pin, ssid, psk, r->bssid[0], r->bssid[1], r->bssid[2], r->bssid[3],
                     r->bssid[4], r->bssid[5], (unsigned)r->channel,
                     r->single_mode ? "single" : "split", (unsigned)r->auth_type,
                     (unsigned)r->encr_type, (unsigned long)r->attempted);
    if (n < 0 || (size_t)n >= cap) {
        return 0u;
    }
    return (size_t)n;
}

static akn_err_t write_all(const char *text, size_t len, const char *name)
{
    akn_file_t *f = NULL;
    akn_err_t err = akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_WRITE_ATOMIC, &f);
    if (err != AKN_OK) {
        return err;
    }
    err = akn_storage_write(f, text, len);
    if (err != AKN_OK) {
        akn_storage_discard(f);
        return err;
    }
    return akn_storage_close(f);
}

static akn_err_t validate_file(const char *text, size_t len, const char *name)
{
    akn_file_t *f = NULL;
    akn_err_t err = akn_storage_open(AKN_DIR_CAPTURES, name, AKN_FILE_READ, &f);
    if (err != AKN_OK) {
        return err;
    }
    char buf[RECORD_MAX];
    size_t got = 0u;
    while (err == AKN_OK && got < len) {
        size_t chunk = 0u;
        err = akn_storage_read(f, buf + got, len - got, &chunk);
        if (err == AKN_OK && chunk == 0u) {
            err = AKN_ERR_IO;
        }
        got += chunk;
    }
    if (err == AKN_OK) {
        char extra = 0;
        size_t chunk = 0u;
        err = akn_storage_read(f, &extra, 1u, &chunk);
        if (err == AKN_OK && chunk != 0u) {
            err = AKN_ERR_IO;
        }
    }
    (void)akn_storage_close(f);
    if (err != AKN_OK) {
        return err;
    }
    return (got == len && memcmp(buf, text, len) == 0) ? AKN_OK : AKN_ERR_IO;
}

akn_err_t wps_store_save(const wps_store_result_t *result, char *path_out, size_t path_cap,
                         uint32_t *saved_index)
{
    if (result == NULL || path_out == NULL || path_cap == 0u || saved_index == NULL ||
        result->pin[0] == '\0') {
        return AKN_ERR_INVALID_ARG;
    }
    path_out[0] = '\0';
    akn_storage_state_t state = akn_storage_state();
    if (state != AKN_STORAGE_MOUNTED) {
        return (state == AKN_STORAGE_EXPORTED) ? AKN_ERR_BUSY : AKN_ERR_STATE;
    }
    char record[RECORD_MAX];
    size_t len = build_record(result, record, sizeof record);
    if (len == 0u) {
        return AKN_ERR_NO_SPACE;
    }
    uint32_t highest = 0u;
    akn_err_t err = akn_storage_list(AKN_DIR_CAPTURES, scan_highest, &highest);
    if (err != AKN_OK) {
        return err;
    }
    uint32_t index = highest + 1u;
    if (index > 9999u) {
        return AKN_ERR_NO_SPACE;
    }
    char name[WPS_STORE_NAME_MAX + 1u];
    int wrote = snprintf(name, sizeof name, "%s%04lu%s", k_prefix, (unsigned long)index,
                         k_suffix);
    if (wrote < 0 || (size_t)wrote >= sizeof name) {
        return AKN_ERR_NO_SPACE;
    }
    err = write_all(record, len, name);
    if (err != AKN_OK) {
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name);
        return err;
    }
    err = validate_file(record, len, name);
    if (err != AKN_OK) {
        (void)akn_storage_remove(AKN_DIR_CAPTURES, name);
        return err;
    }
    int p = snprintf(path_out, path_cap, "captures/%s", name);
    if (p < 0 || (size_t)p >= path_cap) {
        path_out[0] = '\0';
        return AKN_ERR_NO_SPACE;
    }
    *saved_index = index;
    return AKN_OK;
}
