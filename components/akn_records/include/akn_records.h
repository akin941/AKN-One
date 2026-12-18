/*
 * akn_records.h — shared, pure helpers for the read-only record files the
 * device exposes to the Web UI and the Serial CLI (TASKS.md AKN-0039,
 * ADR-0087): the whitelisted name rules and the saved-survey parser.
 *
 * No ESP-IDF header, no I/O, no allocation. The Web UI wrapper
 * web_file_name_valid() delegates to akn_record_name_valid() so both
 * interfaces share one whitelist; webui_services.c and the CLI services both
 * use akn_record_survey_read() so the survey card and the `survey` command
 * show the same rows.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define AKN_RECORD_NAME_MAX          32u    /* storage name limit */
#define AKN_RECORD_SURVEY_MAX_APS    32u    /* rows kept in a survey table */
#define AKN_RECORD_SSID_MAX          32u    /* 802.11 SSID maximum */
#define AKN_RECORD_TEXT_MAX          32u    /* security label bound */
#define AKN_RECORD_SURVEY_MAX_BYTES  65536u /* saved-survey file cap */

/* Storage directory a whitelisted record comes from (fixed, no paths). */
typedef enum {
    AKN_RECORD_DIR_CAPTURES = 0,
    AKN_RECORD_DIR_LOGS,
} akn_record_dir_t;

/*
 * True when name is a whitelisted, path-free capture/log record name;
 * *dir_out (optional) receives its storage directory.
 *   captures/: portal_*.txt, wps_result_*.txt, *.22000
 *   logs/:     wifi_*.txt, uart_*.log
 * 1-32 chars of [A-Za-z0-9._-], not starting with '.', not ending in ".tmp",
 * no ".." substring. Slashes, backslashes, spaces, unicode, control bytes,
 * absolute paths and over-long names are refused.
 */
bool akn_record_name_valid(const char *name, akn_record_dir_t *dir_out);

/* "captures" or "logs". */
const char *akn_record_dir_name(akn_record_dir_t dir);

/* One observed AP from the last saved survey (logs/wifi_NNNN.txt). */
typedef struct {
    char ssid[AKN_RECORD_SSID_MAX + 1u];
    bool hidden;
    char bssid[18];
    uint8_t channel;
    int8_t rssi;
    char security[AKN_RECORD_TEXT_MAX]; /* "WPA2-PSK", "WPA2/3-Personal", ... */
    char wps[12];                        /* "absent", "enabled", "locked", "n/a" */
    char pmf[12];                        /* "n/a", "absent", "capable", "required" */
} akn_record_ap_t;

typedef struct {
    bool available;
    char source[40]; /* e.g. "logs/wifi_0041.txt" */
    uint16_t count;
    akn_record_ap_t aps[AKN_RECORD_SURVEY_MAX_APS];
} akn_record_survey_t;

/*
 * Byte-chunk reader callback: fills buf[0..cap) with up to cap bytes and sets
 * *out_len; *out_len == 0 with AKN_OK means end of file. Any other return is
 * an I/O failure.
 */
typedef akn_err_t (*akn_record_read_fn)(void *ctx, char *buf, size_t cap, size_t *out_len);

/*
 * Parse a saved Wi-Fi survey file (docs/wifi-format.md) fed in chunks by
 * read(). out is zeroed first; work/work_bytes is caller-owned scratch space
 * for the parser state (needs sizeof(wifi_survey_t); pass an aligned object of
 * that type so no allocation is needed). Bounded to
 * AKN_RECORD_SURVEY_MAX_BYTES. On success out->available is true with the rows
 * (at most AKN_RECORD_SURVEY_MAX_APS), out->source is copied and AKN_OK is
 * returned. Returns AKN_ERR_INVALID_ARG for NULL arguments or too-small /
 * misaligned scratch, and AKN_ERR_NOT_FOUND when the stream is empty,
 * malformed, over the limit, has no complete final line, a read fails or no
 * AP was observed. Non-printable SSID bytes become '?'; hidden or empty SSIDs
 * become "(hidden)".
 */
akn_err_t akn_record_survey_read(akn_record_read_fn read, void *ctx, const char *source,
                                 akn_record_survey_t *out, void *work, size_t work_bytes);
