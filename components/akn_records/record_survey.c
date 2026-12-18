/*
 * record_survey.c — saved-survey parser shared by the Web UI dashboard card
 * and the Serial CLI `survey` command (TASKS.md AKN-0039, ADR-0087). Pure C:
 * the pure Wi-Fi log/survey/security parsers from akn_wifi do the grammar;
 * this file turns their rows into the bounded neutral table both callers show.
 */
#include "akn_records.h"

#include <stdio.h>
#include <string.h>

#include "sec_audit.h"
#include "survey.h"
#include "wifi_log.h"

akn_err_t akn_record_survey_read(akn_record_read_fn read, void *ctx, const char *source,
                                 akn_record_survey_t *out, void *work, size_t work_bytes)
{
    if (read == NULL || source == NULL || out == NULL || work == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    if (work_bytes < sizeof(wifi_survey_t) ||
        ((uintptr_t)work % _Alignof(wifi_survey_t)) != 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    wifi_survey_t *s = (wifi_survey_t *)work;
    survey_init(s);
    char chunk[128];
    char line[WIFI_LOG_LINE];
    size_t line_len = 0u;
    size_t total = 0u;
    bool ok = true;
    for (;;) {
        size_t got = 0u;
        if (read(ctx, chunk, sizeof chunk, &got) != AKN_OK || got > sizeof chunk) {
            ok = false;
            break;
        }
        if (got == 0u) {
            break;
        }
        total += got;
        if (total > AKN_RECORD_SURVEY_MAX_BYTES) {
            ok = false;
            break;
        }
        for (size_t i = 0u; i < got; i++) {
            if (chunk[i] == '\n') {
                if (line_len >= sizeof line) {
                    ok = false;
                    break;
                }
                line[line_len] = '\0';
                if (wifi_log_parse_line(s, line) != AKN_OK) {
                    ok = false;
                    break;
                }
                line_len = 0u;
            } else if (line_len + 1u < sizeof line) {
                line[line_len++] = chunk[i];
            } else {
                ok = false;
                break;
            }
        }
        if (!ok) {
            break;
        }
    }
    if (!ok || line_len != 0u) {
        return AKN_ERR_NOT_FOUND;
    }
    size_t n = survey_ap_count(s);
    if (n == 0u) {
        return AKN_ERR_NOT_FOUND;
    }
    out->available = true;
    (void)snprintf(out->source, sizeof out->source, "%s", source);
    if (n > AKN_RECORD_SURVEY_MAX_APS) {
        n = AKN_RECORD_SURVEY_MAX_APS;
    }
    out->count = (uint16_t)n;
    for (size_t i = 0u; i < n; i++) {
        const wifi_ap_t *ap = survey_ap_at(s, i);
        akn_record_ap_t *d = &out->aps[i];
        const uint8_t *b = ap->bssid;
        d->hidden = ap->hidden || ap->ssid_len == 0u;
        if (d->hidden) {
            (void)snprintf(d->ssid, sizeof d->ssid, "(hidden)");
        } else {
            size_t len = ap->ssid_len > AKN_RECORD_SSID_MAX ? AKN_RECORD_SSID_MAX : ap->ssid_len;
            for (size_t j = 0u; j < len; j++) {
                uint8_t c = ap->ssid[j];
                d->ssid[j] = (c >= 0x20u && c <= 0x7Eu) ? (char)c : '?';
            }
            d->ssid[len] = '\0';
        }
        (void)snprintf(d->bssid, sizeof d->bssid, "%02x:%02x:%02x:%02x:%02x:%02x", b[0], b[1],
                       b[2], b[3], b[4], b[5]);
        d->channel = ap->channel;
        d->rssi = ap->rssi_last;
        if (ap->sec_valid) {
            (void)snprintf(d->security, sizeof d->security, "%s",
                           sec_audit_security_str(&ap->sec));
            (void)snprintf(d->wps, sizeof d->wps, "%s", sec_audit_wps_str(&ap->sec));
            (void)snprintf(d->pmf, sizeof d->pmf, "%s", sec_audit_pmf_str(&ap->sec));
        } else {
            (void)snprintf(d->security, sizeof d->security, "unknown");
            (void)snprintf(d->wps, sizeof d->wps, "n/a");
            (void)snprintf(d->pmf, sizeof d->pmf, "n/a");
        }
    }
    return AKN_OK;
}
