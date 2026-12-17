/*
 * wifi_log.h — the Wi-Fi half of the survey file (TASKS.md AKN-1008, ADR-0027,
 * docs/wifi-format.md): logs/wifi_NNNN.txt produced line by line from a survey
 * snapshot and its capture ring, the file names, and the checksum the app reads a
 * saved file back against. Pure: no ESP-IDF, no I/O, no allocation.
 *
 * Aggregate and header fields only (SECURITY_SCOPE §2): channel counts and RSSI,
 * the distinct BSSIDs, and the capture summaries of survey.h — never a frame body,
 * an SSID or any key material. The file goes to the user's own card, never to the
 * console.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "survey.h"

#define WIFI_LOG_LINE       256u /* bytes any line of the file needs incl. NUL */
#define WIFI_LOG_NAME_MAX   14u /* "wifi_NNNN.txt" + NUL */
#define WIFI_LOG_NUMBER_MAX 9999u
#define WIFI_LOG_HASH_INIT  2166136261u /* FNV-1a 32-bit offset basis */
#define WIFI_LOG_HEADER     "# akn-one wifi survey v2"

typedef struct {
    const wifi_survey_t *survey;
    const wifi_capture_t *capture;
} wifi_log_src_t;

/*
 * The line at *cursor (start at 0) into out[0..n), newline included, and *len its
 * length; *cursor advances past it. In order: WIFI_LOG_HEADER; `wifi channel=<c>
 * aps=<n> frames=<total> captures=<held>/<pushed>`; `chan=<n> frames=<f>
 * rssi=<min>/<max>/<last>` for each channel that saw a frame; one `ap=<bssid>
 * ssid=<hex|-> channel=<c> band=2.4 phy=<phy> rssi=<last>/<min>/<max> frames=<n>
 * first=<us> last=<us>` per AP table entry, first seen first; one `sec=<bssid> ...`
 * audit line per AP; then the held capture summaries, oldest first, as
 * capture_format() lines. AKN_OK with *len == 0 after the last line.
 * AKN_ERR_INVALID_ARG, writing nothing, for a NULL argument or n < WIFI_LOG_LINE.
 */
akn_err_t wifi_log_line(const wifi_log_src_t *src, uint32_t *cursor, char *out, size_t n,
                          size_t *len);

/*
 * Read one line of a saved file back into a survey snapshot (AKN-0005): parses
 * `wifi channel=`, `chan=`, `ap=` and `sec=` lines; header, capture-summary,
 * BLE and `-- end --` lines are ignored. `line` may end in '\n'. Returns
 * AKN_OK for an understood or ignored line, AKN_ERR_INVALID_ARG for a NULL
 * argument or a malformed `wifi`/`chan`/`ap`/`sec` line. s is zeroed by the
 * caller before the first line.
 */
akn_err_t wifi_log_parse_line(wifi_survey_t *s, const char *line);

/* "wifi_<number as 4 digits>.txt" for 1..WIFI_LOG_NUMBER_MAX into out (>= WIFI_LOG_NAME_MAX).
 * AKN_ERR_INVALID_ARG otherwise. */
akn_err_t wifi_log_name(uint32_t number, char *out, size_t n);

/* The number of a name wifi_log_name() makes, or 0 for any other name. */
uint32_t wifi_log_name_number(const char *name);

/* The name after `highest` (0: none yet); AKN_ERR_NO_SPACE once 9999 is used. */
akn_err_t wifi_log_name_next(uint32_t highest, char *out, size_t n);

/* FNV-1a over buf[0..n), continuing from h (WIFI_LOG_HASH_INIT to start). buf may be
 * NULL only when n is 0. */
uint32_t wifi_log_hash(uint32_t h, const void *buf, size_t n);
