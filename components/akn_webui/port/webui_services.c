/*
 * webui_services.c — read-only data hooks for the Web UI (TASKS.md AKN-0038,
 * ADR-0086). Target-only, called from the Web UI server task: storage summary
 * and diagnostics for the dashboard, the last saved survey (logs/wifi_NNNN.txt
 * parsed with wifi_log_parse_line) and whitelisted file listing/reading for
 * /files and /file. No radio call, no TX action and no file content logging.
 */
#include "webui_services.h"

#include <stdio.h>
#include <string.h>

#include "akn_diag.h"
#include "akn_storage.h"
#include "survey.h"
#include "wifi_log.h"

/* Last saved survey (logs/wifi_NNNN.txt) parsed for the dashboard card and the
 * read-only file hooks (/files, /file). Only the server task touches these. */
static wifi_survey_t s_port_survey;

static web_store_status_t map_store_err(akn_err_t e)
{
    switch (e) {
        case AKN_OK:
            return WEB_STORE_OK;
        case AKN_ERR_NOT_FOUND:
            return WEB_STORE_NOT_FOUND;
        case AKN_ERR_STATE:
        case AKN_ERR_BUSY:
            return WEB_STORE_UNAVAILABLE;
        default:
            return WEB_STORE_IO;
    }
}

static akn_dir_t dir_of(web_file_dir_t dir)
{
    return dir == WEB_FILE_DIR_LOGS ? AKN_DIR_LOGS : AKN_DIR_CAPTURES;
}

static void svc_status_extra(void *ctx, web_status_t *st)
{
    (void)ctx;
    akn_diag_snapshot_t d;
    if (akn_diag_snapshot(&d) == AKN_OK) {
        st->diag_valid = true;
        st->cpu_load_pct = d.cpu_load_pct;
        st->heap_min = d.heap_min;
        st->task_count = d.task_count;
        st->fps_x10 = d.fps_x10;
    }
    akn_storage_state_t ss = akn_storage_state();
    (void)snprintf(st->storage_state, sizeof st->storage_state, "%s", akn_storage_state_str(ss));
    st->storage_mounted = (ss == AKN_STORAGE_MOUNTED);
    if (st->storage_mounted) {
        akn_medium_space_t sp;
        if (akn_storage_space(&sp) == AKN_OK) {
            uint64_t tot = sp.total_bytes / 1024u;
            uint64_t fre = sp.free_bytes / 1024u;
            st->storage_total_kb = tot > UINT32_MAX ? UINT32_MAX : (uint32_t)tot;
            st->storage_free_kb = fre > UINT32_MAX ? UINT32_MAX : (uint32_t)fre;
        }
    }
}

typedef struct {
    uint32_t best;
    char name[16];
} survey_scan_t;

static bool survey_scan(const char *name, uint32_t size, void *ctx)
{
    (void)size;
    survey_scan_t *sc = ctx;
    uint32_t n = wifi_log_name_number(name);
    if (n > sc->best) {
        sc->best = n;
        (void)snprintf(sc->name, sizeof sc->name, "%s", name);
    }
    return true;
}

static void svc_survey(void *ctx, web_survey_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    survey_scan_t sc = {0};
    if (akn_storage_list(AKN_DIR_LOGS, survey_scan, &sc) != AKN_OK || sc.best == 0u) {
        return;
    }
    akn_file_t *f = NULL;
    if (akn_storage_open(AKN_DIR_LOGS, sc.name, AKN_FILE_READ, &f) != AKN_OK) {
        return;
    }
    survey_init(&s_port_survey);
    char chunk[128];
    char line[WIFI_LOG_LINE];
    size_t line_len = 0u;
    size_t total = 0u;
    bool ok = true;
    for (;;) {
        size_t got = 0u;
        if (akn_storage_read(f, chunk, sizeof chunk, &got) != AKN_OK) {
            ok = false;
            break;
        }
        if (got == 0u) {
            break;
        }
        total += got;
        if (total > 65536u) {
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
                if (wifi_log_parse_line(&s_port_survey, line) != AKN_OK) {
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
    (void)akn_storage_close(f);
    if (!ok || line_len != 0u) {
        return;
    }
    size_t n = survey_ap_count(&s_port_survey);
    if (n == 0u) {
        return;
    }
    out->available = true;
    (void)snprintf(out->source, sizeof out->source, "logs/%s", sc.name);
    if (n > WEB_SURVEY_MAX_APS) {
        n = WEB_SURVEY_MAX_APS;
    }
    out->count = (uint16_t)n;
    for (size_t i = 0u; i < n; i++) {
        const wifi_ap_t *ap = survey_ap_at(&s_port_survey, i);
        web_survey_ap_t *d = &out->aps[i];
        const uint8_t *b = ap->bssid;
        d->hidden = ap->hidden || ap->ssid_len == 0u;
        if (d->hidden) {
            (void)snprintf(d->ssid, sizeof d->ssid, "(hidden)");
        } else {
            size_t len = ap->ssid_len > WEB_SURVEY_SSID_MAX ? WEB_SURVEY_SSID_MAX : ap->ssid_len;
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
}

typedef struct {
    web_file_dir_t dir;
    web_file_visit_fn visit;
    void *vctx;
} list_adapter_t;

static bool list_adapter(const char *name, uint32_t size, void *ctx)
{
    list_adapter_t *a = ctx;
    return a->visit(a->dir, name, size, a->vctx);
}

static web_store_status_t svc_list(void *ctx, web_file_dir_t dir, web_file_visit_fn visit,
                                   void *vctx)
{
    (void)ctx;
    if (visit == NULL) {
        return WEB_STORE_IO;
    }
    list_adapter_t a = {.dir = dir, .visit = visit, .vctx = vctx};
    return map_store_err(akn_storage_list(dir_of(dir), list_adapter, &a));
}

static web_store_status_t svc_read(void *ctx, web_file_dir_t dir, const char *name, char *buf,
                                   size_t cap, size_t *out_len)
{
    (void)ctx;
    if (buf == NULL || out_len == NULL) {
        return WEB_STORE_IO;
    }
    akn_file_t *f = NULL;
    akn_err_t e = akn_storage_open(dir_of(dir), name, AKN_FILE_READ, &f);
    if (e != AKN_OK) {
        return map_store_err(e);
    }
    size_t total = 0u;
    for (;;) {
        if (total >= cap) {
            char extra = 0;
            size_t got_extra = 0u;
            e = akn_storage_read(f, &extra, 1u, &got_extra);
            (void)akn_storage_close(f);
            if (e != AKN_OK) {
                return WEB_STORE_IO;
            }
            if (got_extra > 0u) {
                return WEB_STORE_TOO_LARGE;
            }
            *out_len = total;
            return WEB_STORE_OK;
        }
        size_t got = 0u;
        e = akn_storage_read(f, buf + total, cap - total, &got);
        if (e != AKN_OK) {
            (void)akn_storage_close(f);
            return WEB_STORE_IO;
        }
        if (got == 0u) {
            break;
        }
        total += got;
    }
    if (akn_storage_close(f) != AKN_OK) {
        return WEB_STORE_IO;
    }
    *out_len = total;
    return WEB_STORE_OK;
}



static const web_http_services_t s_services = {
    .ctx = NULL,
    .status_extra = svc_status_extra,
    .survey = svc_survey,
    .list = svc_list,
    .read = svc_read,
};

const web_http_services_t *webui_services_get(void)
{
    return &s_services;
}
