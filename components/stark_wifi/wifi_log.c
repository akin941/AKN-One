/*
 * wifi_log.c — the Wi-Fi half of the survey file (TASKS.md STARK-1008). See wifi_log.h.
 */
#include "wifi_log.h"

#include <stdio.h>
#include <string.h>

/* Where each section of the file starts, in cursor positions. */
enum { POS_HEADER = 0, POS_SUMMARY = 1, POS_CHAN = 2, POS_AP = POS_CHAN + WIFI_SURVEY_CHANNELS };

static uint32_t frames_total(const wifi_survey_t *s)
{
    uint32_t total = 0;
    for (size_t i = 0; i < WIFI_SURVEY_CHANNELS; i++) {
        total += s->chan[i].frames;
    }
    return total;
}

/* The held summary `i` (0 = oldest). */
static const wifi_capture_rec_t *held(const wifi_capture_t *c, uint32_t i)
{
    uint32_t first = c->count < WIFI_CAPTURE_RING ? 0u : c->head;
    return &c->rec[(first + i) % WIFI_CAPTURE_RING];
}

static stark_err_t emit(char *out, size_t n, size_t *len, int wrote)
{
    if (wrote < 0 || (size_t)wrote + 2u > n) {
        out[0] = '\0';
        return STARK_ERR_INVALID_ARG;
    }
    out[wrote] = '\n';
    out[wrote + 1] = '\0';
    *len = (size_t)wrote + 1u;
    return STARK_OK;
}

stark_err_t wifi_log_line(const wifi_log_src_t *src, uint32_t *cursor, char *out, size_t n,
                          size_t *len)
{
    if (src == NULL || src->survey == NULL || src->capture == NULL || cursor == NULL ||
        out == NULL || len == NULL || n < WIFI_LOG_LINE) {
        return STARK_ERR_INVALID_ARG;
    }
    const wifi_survey_t *s = src->survey;
    const wifi_capture_t *c = src->capture;
    uint16_t aps =
        s->bssid_count < WIFI_SURVEY_MAX_BSSIDS ? s->bssid_count : (uint16_t)WIFI_SURVEY_MAX_BSSIDS;
    uint32_t pos_cap = POS_AP + aps;
    uint32_t held_n = capture_len(c);
    *len = 0;
    out[0] = '\0';
    for (;;) {
        uint32_t at = *cursor;
        if (at >= pos_cap + held_n) {
            return STARK_OK; /* past the last line */
        }
        (*cursor)++;
        if (at == POS_HEADER) {
            return emit(out, n, len, snprintf(out, n, "%s", WIFI_LOG_HEADER));
        }
        if (at == POS_SUMMARY) {
            return emit(out, n, len,
                        snprintf(out, n, "wifi channel=%u aps=%u frames=%lu captures=%lu/%lu",
                                 s->cur_channel, aps, (unsigned long)frames_total(s),
                                 (unsigned long)held_n, (unsigned long)c->count));
        }
        if (at < POS_AP) {
            const wifi_chan_stat_t *st = &s->chan[at - POS_CHAN];
            if (st->frames == 0u) {
                continue; /* only channels that saw a frame */
            }
            return emit(out, n, len,
                        snprintf(out, n, "chan=%lu frames=%lu rssi=%d/%d/%d",
                                 (unsigned long)at - (unsigned long)POS_CHAN + 1ul,
                                 (unsigned long)st->frames, st->rssi_min, st->rssi_max,
                                 st->rssi_last));
        }
        if (at < pos_cap) {
            const uint8_t *b = s->bssids[at - POS_AP];
            return emit(out, n, len,
                        snprintf(out, n, "ap=%02x:%02x:%02x:%02x:%02x:%02x", b[0], b[1], b[2], b[3],
                                 b[4], b[5]));
        }
        stark_err_t err = capture_format(held(c, at - pos_cap), out, n);
        if (err != STARK_OK) {
            return err;
        }
        return emit(out, n, len, (int)strlen(out));
    }
}

stark_err_t wifi_log_name(uint32_t number, char *out, size_t n)
{
    if (out == NULL || n < WIFI_LOG_NAME_MAX || number == 0u || number > WIFI_LOG_NUMBER_MAX) {
        return STARK_ERR_INVALID_ARG;
    }
    (void)snprintf(out, n, "wifi_%04u.txt", (unsigned)number);
    return STARK_OK;
}

uint32_t wifi_log_name_number(const char *name)
{
    if (name == NULL || strlen(name) != WIFI_LOG_NAME_MAX - 1u || strncmp(name, "wifi_", 5) != 0 ||
        strcmp(name + 9, ".txt") != 0) {
        return 0u;
    }
    uint32_t v = 0;
    for (size_t i = 5; i < 9u; i++) {
        if (name[i] < '0' || name[i] > '9') {
            return 0u;
        }
        v = v * 10u + (uint32_t)(name[i] - '0');
    }
    return v;
}

stark_err_t wifi_log_name_next(uint32_t highest, char *out, size_t n)
{
    if (out == NULL || n < WIFI_LOG_NAME_MAX) {
        return STARK_ERR_INVALID_ARG;
    }
    if (highest >= WIFI_LOG_NUMBER_MAX) {
        return STARK_ERR_NO_SPACE;
    }
    return wifi_log_name(highest + 1u, out, n);
}

uint32_t wifi_log_hash(uint32_t h, const void *buf, size_t n)
{
    const uint8_t *p = buf;
    for (size_t i = 0; i < n; i++) {
        h ^= p[i];
        h *= 16777619u;
    }
    return h;
}
