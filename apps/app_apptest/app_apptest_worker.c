/*
 * app_apptest_worker.c — App Test's worker and fault items (TASKS.md
 * AKN-0108): a worker that reports progress and stops when asked, a fault
 * raised on the UI task, one raised by the worker, and a worker that ignores
 * the stop request (the join timeout path).
 */
#include "apptest.h"
#include "akn_app.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "akn_log.h"

static void demo(void *ctx)
{
    (void)ctx;
    for (int32_t n = 1; !akn_app_worker_should_stop(); n++) {
        akn_event_t e = {.type = AKN_EVT_APP_REQUEST};
        e.app.id = AKN_APP_REQ_NOTIFY;
        e.app.arg = n;
        (void)akn_event_publish(&e);
        akn_hal_delay_ms(200);
    }
}

static void fail_here(void *ctx)
{
    (void)ctx;
    akn_app_fail(AKN_ERR_TIMEOUT);
}

static void ignore_stop(void *ctx)
{
    (void)ctx;
    for (;;) {
        akn_hal_delay_ms(50); /* never polls akn_app_worker_should_stop() */
    }
}

static void start(akn_app_worker_fn fn, const char *what)
{
    akn_err_t err = akn_app_worker_start(fn, NULL);
    if (err == AKN_OK) {
        AKN_LOGI("apptest", "worker started: %s", what);
    } else {
        AKN_LOGW("apptest", "worker %s not started: %s", what, akn_err_str(err));
    }
}

void apptest_run(size_t which)
{
    switch (which) {
        case 0:
            start(demo, "demo");
            break;
        case 1:
            akn_app_fail(AKN_ERR_IO);
            break;
        case 2:
            start(fail_here, "fail");
            break;
        default:
            start(ignore_stop, "ignore-stop");
            break;
    }
}
