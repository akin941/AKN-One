/*
 * cli_services.c — target-only read-only hooks for the Serial CLI (TASKS.md
 * AKN-0039, ADR-0087). Called from the CLI task only: diagnostics snapshot,
 * storage state/space/listing, newest saved survey via the shared
 * akn_record_survey_read() parser, registered self-test rows, streamed file
 * reads with the 4096-byte cap and esp_restart() for `reboot confirm`.
 * No radio call, no write/remove, no file content logging.
 */
#include "cli_services.h"

#include <stdio.h>
#include <string.h>

#include "akn_board.h"
#include "akn_diag.h"
#include "akn_storage.h"
#include "esp_attr.h"
#include "esp_app_desc.h"
#include "esp_heap_caps.h"
#include "esp_system.h"
#include "esp_timer.h"
#include "survey.h"
#include "wifi_log.h"

/* Parser scratch for the shared survey reader (large; PSRAM keeps the
 * internal-RAM boot heap floor, ADR-0031). Only the CLI task touches it. */
static EXT_RAM_BSS_ATTR wifi_survey_t s_survey_work;

static const char *reset_reason_str(void)
{
    esp_reset_reason_t r = esp_reset_reason();
    if (r == ESP_RST_POWERON) {
        return "poweron";
    }
    if (r == ESP_RST_EXT) {
        return "external";
    }
    if (r == ESP_RST_SW) {
        return "software";
    }
    if (r == ESP_RST_PANIC) {
        return "panic";
    }
    if (r == ESP_RST_INT_WDT) {
        return "int_wdt";
    }
    if (r == ESP_RST_TASK_WDT) {
        return "task_wdt";
    }
    if (r == ESP_RST_WDT) {
        return "wdt";
    }
    if (r == ESP_RST_DEEPSLEEP) {
        return "deepsleep";
    }
    if (r == ESP_RST_BROWNOUT) {
        return "brownout";
    }
    if (r == ESP_RST_SDIO) {
        return "sdio";
    }
    if (r == ESP_RST_USB) {
        return "usb";
    }
    if (r == ESP_RST_JTAG) {
        return "jtag";
    }
    if (r == ESP_RST_EFUSE) {
        return "efuse";
    }
    if (r == ESP_RST_PWR_GLITCH) {
        return "pwr_glitch";
    }
    if (r == ESP_RST_CPU_LOCKUP) {
        return "cpu_lockup";
    }
    return "unknown";
}

static void extract_commit(const char *ver, char *out, size_t cap)
{
    out[0] = '\0';
    const char *g = strstr(ver, "-g");
    if (g == NULL) {
        return;
    }
    g += 2;
    size_t n = 0u;
    while (g[n] != '\0' && g[n] != '-' && n + 1u < cap) {
        out[n] = g[n];
        n++;
    }
    out[n] = '\0';
}

static void svc_info(void *ctx, cli_info_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    const esp_app_desc_t *desc = esp_app_get_description();
    const char *ver = (desc != NULL && desc->version[0] != '\0') ? desc->version : "dev";
    (void)snprintf(out->fw_version, sizeof out->fw_version, "%s", ver);
    extract_commit(ver, out->fw_commit, sizeof out->fw_commit);
    if (out->fw_commit[0] == '\0') {
        (void)snprintf(out->fw_commit, sizeof out->fw_commit, "%s", ver);
    }
    if (desc != NULL) {
        (void)snprintf(out->build_time, sizeof out->build_time, "%s %s", desc->date,
                       desc->time);
    }
    const char *board = akn_board_name();
    (void)snprintf(out->board, sizeof out->board, "%s", board != NULL ? board : "unknown");
    (void)snprintf(out->reset_reason, sizeof out->reset_reason, "%s", reset_reason_str());
    akn_diag_snapshot_t d;
    if (akn_diag_snapshot(&d) == AKN_OK) {
        out->uptime_s = d.uptime_s;
        out->heap_free = d.heap_free;
        out->heap_min = d.heap_min;
    } else {
        out->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
        const uint32_t caps = MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT;
        out->heap_free = (uint32_t)heap_caps_get_free_size(caps);
        out->heap_min = (uint32_t)heap_caps_get_minimum_free_size(caps);
    }
}

static void svc_storage(void *ctx, cli_storage_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    akn_storage_state_t ss = akn_storage_state();
    (void)snprintf(out->state, sizeof out->state, "%s", akn_storage_state_str(ss));
    out->mounted = (ss == AKN_STORAGE_MOUNTED);
    if (out->mounted) {
        akn_medium_space_t sp;
        if (akn_storage_space(&sp) == AKN_OK) {
            uint64_t tot = sp.total_bytes / 1024u;
            uint64_t fre = sp.free_bytes / 1024u;
            out->total_kb = tot > UINT32_MAX ? UINT32_MAX : (uint32_t)tot;
            out->free_kb = fre > UINT32_MAX ? UINT32_MAX : (uint32_t)fre;
        }
    }
}

typedef struct {
    uint32_t best;
    char name[WIFI_LOG_NAME_MAX];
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

static akn_err_t survey_chunk(void *ctx, char *buf, size_t cap, size_t *out_len)
{
    akn_file_t *f = ctx;
    size_t got = 0u;
    akn_err_t e = akn_storage_read(f, buf, cap, &got);
    *out_len = got;
    return e;
}

static void svc_survey(void *ctx, akn_record_survey_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    survey_scan_t sc;
    memset(&sc, 0, sizeof sc);
    if (akn_storage_list(AKN_DIR_LOGS, survey_scan, &sc) != AKN_OK || sc.best == 0u) {
        return;
    }
    akn_file_t *f = NULL;
    if (akn_storage_open(AKN_DIR_LOGS, sc.name, AKN_FILE_READ, &f) != AKN_OK) {
        return;
    }
    char source[40];
    (void)snprintf(source, sizeof source, "logs/%s", sc.name);
    (void)akn_record_survey_read(survey_chunk, f, source, out, &s_survey_work,
                                 sizeof s_survey_work);
    (void)akn_storage_close(f);
}

typedef struct {
    akn_record_dir_t dir;
    cli_file_visit_fn visit;
    void *vctx;
} list_adapter_t;

static bool list_adapter(const char *name, uint32_t size, void *ctx)
{
    list_adapter_t *a = ctx;
    return a->visit(a->dir, name, size, a->vctx);
}

static akn_dir_t dir_of(akn_record_dir_t dir)
{
    return dir == AKN_RECORD_DIR_LOGS ? AKN_DIR_LOGS : AKN_DIR_CAPTURES;
}

static cli_store_status_t map_store_err(akn_err_t e)
{
    if (e == AKN_OK) {
        return CLI_STORE_OK;
    }
    if (e == AKN_ERR_NOT_FOUND) {
        return CLI_STORE_NOT_FOUND;
    }
    if (e == AKN_ERR_STATE || e == AKN_ERR_BUSY) {
        return CLI_STORE_UNAVAILABLE;
    }
    return CLI_STORE_IO;
}

static cli_store_status_t svc_list(void *ctx, akn_record_dir_t dir, cli_file_visit_fn visit,
                                   void *vctx)
{
    (void)ctx;
    if (visit == NULL) {
        return CLI_STORE_IO;
    }
    list_adapter_t a = {.dir = dir, .visit = visit, .vctx = vctx};
    return map_store_err(akn_storage_list(dir_of(dir), list_adapter, &a));
}

/*
 * Streamed read with the CLI cap: pass 1 counts the file, refusing oversized
 * files before any byte is emitted; pass 2 re-opens and streams it.
 */
static cli_store_status_t svc_read(void *ctx, akn_record_dir_t dir, const char *name,
                                   uint32_t max_bytes, cli_write_fn emit, void *emit_ctx,
                                   uint32_t *file_size)
{
    (void)ctx;
    if (name == NULL || emit == NULL || file_size == NULL) {
        return CLI_STORE_IO;
    }
    *file_size = 0u;
    akn_file_t *f = NULL;
    akn_err_t e = akn_storage_open(dir_of(dir), name, AKN_FILE_READ, &f);
    if (e != AKN_OK) {
        return map_store_err(e);
    }
    char scratch[256];
    uint64_t total = 0u;
    for (;;) {
        size_t got = 0u;
        e = akn_storage_read(f, scratch, sizeof scratch, &got);
        if (e != AKN_OK) {
            (void)akn_storage_close(f);
            return CLI_STORE_IO;
        }
        if (got == 0u) {
            break;
        }
        total += got;
        if (total > 0xFFFFFFFFu) {
            total = 0xFFFFFFFFu;
        }
    }
    if (akn_storage_close(f) != AKN_OK) {
        return CLI_STORE_IO;
    }
    *file_size = (uint32_t)total;
    if (total > max_bytes) {
        return CLI_STORE_TOO_LARGE;
    }
    if (total == 0u) {
        return CLI_STORE_OK;
    }
    f = NULL;
    e = akn_storage_open(dir_of(dir), name, AKN_FILE_READ, &f);
    if (e != AKN_OK) {
        return map_store_err(e);
    }
    uint32_t emitted = 0u;
    for (;;) {
        size_t got = 0u;
        e = akn_storage_read(f, scratch, sizeof scratch, &got);
        if (e != AKN_OK) {
            (void)akn_storage_close(f);
            return CLI_STORE_IO;
        }
        if (got == 0u) {
            break;
        }
        if (emitted + got > max_bytes) {
            (void)akn_storage_close(f);
            return CLI_STORE_TOO_LARGE;
        }
        emit(emit_ctx, scratch, got);
        emitted += (uint32_t)got;
    }
    if (akn_storage_close(f) != AKN_OK) {
        return CLI_STORE_IO;
    }
    return CLI_STORE_OK;
}

static const char *selftest_result_str(akn_selftest_result_t r)
{
    if (r == ST_PASS) {
        return "pass";
    }
    if (r == ST_FAIL) {
        return "fail";
    }
    if (r == ST_SKIP) {
        return "skip";
    }
    if (r == ST_ATTESTED) {
        return "attested";
    }
    if (r == ST_NOT_RUN) {
        return "not run";
    }
    return "unknown";
}

static bool svc_selftest(void *ctx, cli_selftest_t *out)
{
    (void)ctx;
    memset(out, 0, sizeof *out);
    akn_selftest_row_t rows[AKN_SELFTEST_MAX];
    size_t n = akn_selftest_results(rows, AKN_SELFTEST_MAX);
    if (n == 0u) {
        return false;
    }
    if (n > CLI_SELFTEST_MAX) {
        n = CLI_SELFTEST_MAX;
    }
    out->count = (uint8_t)n;
    for (size_t i = 0u; i < n; i++) {
        cli_selftest_row_t *d = &out->rows[i];
        (void)snprintf(d->name, sizeof d->name, "%s", rows[i].name);
        (void)snprintf(d->result, sizeof d->result, "%s", selftest_result_str(rows[i].result));
        (void)snprintf(d->evidence, sizeof d->evidence, "%s", rows[i].evidence);
        d->ms = rows[i].ms;
    }
    return true;
}

static void svc_reboot(void *ctx)
{
    (void)ctx;
    esp_restart();
}

static const cli_services_t s_services = {
    .ctx = NULL,
    .info = svc_info,
    .storage = svc_storage,
    .survey = svc_survey,
    .selftest = svc_selftest,
    .list = svc_list,
    .read = svc_read,
    .reboot = svc_reboot,
};

const cli_services_t *cli_services_get(void)
{
    return &s_services;
}
