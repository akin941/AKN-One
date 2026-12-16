/*
 * power_bridge.c — app worker -> power service (power_bridge.h). Events arrive on the UI task, the
 * power service's task.
 *
 * NOTE: the worker announces exactly one end per start (app_worker.c). Should the bus drop an end
 * (it drops its oldest event when full), the hold stays in and the screen stays on: the safe way
 * round for visible work.
 */
#include "power_bridge.h"

#include "stark_app.h"
#include "stark_event.h"
#include "stark_power.h"

static void on_worker(const stark_event_t *e, void *ctx)
{
    (void)ctx;
    if (e->system.id != STARK_SYS_APP_WORKER) {
        return;
    }
    if (e->system.arg != 0) {
        stark_power_hold();
    } else {
        stark_power_release();
    }
}

stark_err_t power_bridge_init(void)
{
    return stark_event_subscribe(STARK_EVT_MASK(STARK_EVT_SYSTEM), on_worker, NULL);
}
