/*
 * selftest_svc.c — the self-test service (selftest_svc.h): the akn_selftest_*() calls of
 * akn_diag.h over one selftest_core instance, the log lines and the events.
 */
#include <stdbool.h>
#include "selftest_core.h"
#include "selftest_svc.h"
#include "akn_event.h"
#include "akn_log.h"

static selftest_t s_selftest;
static bool s_ready;
static akn_selftest_export_fn s_export;

/*
 * `selftest: <name> <result> <evidence>` (the name in lower case: "selftest: ram pass 32768 B"),
 * then a step event; when the last row was filled, `selftest: summary <counts>` and a done event.
 */
static void notify(void *ctx, size_t index, const akn_selftest_row_t *row, const char *summary)
{
    (void)ctx;
    (void)index;
    char name[24];
    size_t i = 0;
    for (; row->name[i] != '\0' && i < sizeof name - 1u; i++) {
        char c = row->name[i];
        name[i] = (char)((c >= 'A' && c <= 'Z') ? (c - 'A' + 'a') : c);
    }
    name[i] = '\0';
    AKN_LOGI("selftest", "%s %s%s%s", name, selftest_result_name(row->result),
               row->evidence[0] != '\0' ? " " : "", row->evidence);
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_SELFTEST;
    e.system.arg = AKN_SELFTEST_EVT_STEP;
    (void)akn_event_publish(&e);
    if (summary != NULL) {
        AKN_LOGI("selftest", "summary %s", summary);
        e.system.arg = AKN_SELFTEST_EVT_DONE;
        (void)akn_event_publish(&e);
    }
}

void selftest_svc_init(uint32_t (*now_ms)(void *ctx), void (*lock)(void *ctx),
                       void (*unlock)(void *ctx))
{
    const selftest_io_t io = {.now_ms = now_ms, .lock = lock, .unlock = unlock, .notify = notify};
    selftest_init(&s_selftest, &io);
    s_export = NULL;
    s_ready = true;
}

akn_err_t akn_selftest_register(const akn_selftest_check_t *table, size_t n)
{
    return s_ready ? selftest_register(&s_selftest, table, n) : AKN_ERR_STATE;
}

akn_err_t akn_selftest_run(size_t index)
{
    return s_ready ? selftest_run(&s_selftest, index) : AKN_ERR_STATE;
}

void akn_selftest_report(size_t index, akn_selftest_result_t r, const char *evidence)
{
    if (s_ready) {
        (void)selftest_report_result(&s_selftest, index, r, evidence);
    }
}

size_t akn_selftest_results(akn_selftest_row_t *out, size_t max)
{
    return s_ready ? selftest_results(&s_selftest, out, max) : 0u;
}

void akn_selftest_set_export(akn_selftest_export_fn fn)
{
    s_export = fn;
}

akn_err_t akn_selftest_export(char *name, size_t cap, size_t *bytes)
{
    return s_export != NULL ? s_export(name, cap, bytes) : AKN_ERR_STATE;
}
