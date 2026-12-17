/*
 * power_bridge.c — app worker -> power service (power_bridge.h). Events arrive on the UI task, the
 * power service's task.
 *
 * NOTE: the worker announces exactly one end per start (app_worker.c). Should the bus drop an end
 * (it drops its oldest event when full), the hold stays in and the screen stays on: the safe way
 * round for visible work.
 */
#include "power_bridge.h"

#include "akn_app.h"
#include "akn_event.h"
#include "akn_power.h"

static void on_worker(const akn_event_t *e, void *ctx)
{
    (void)ctx;
    if (e->system.id != AKN_SYS_APP_WORKER) {
        return;
    }
    if (e->system.arg != 0) {
        akn_power_hold();
    } else {
        akn_power_release();
    }
}

akn_err_t power_bridge_init(void)
{
    return akn_event_subscribe(AKN_EVT_MASK(AKN_EVT_SYSTEM), on_worker, NULL);
}
