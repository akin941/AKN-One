/*
 * ui_port_event.c — host UI test port: the akn_event.h API over the
 * production core (akn_event_core.c), single-threaded, so the lock is a
 * no-op and wait() never blocks: AKN_OK iff an event is pending.
 */
#include "akn_event.h"
#include "sdkconfig.h"
#include "akn_event_core.h"

static akn_event_core_t s_bus;
static akn_event_t s_storage[CONFIG_AKN_EVENT_QUEUE_LEN];
static bool s_ready;

static void no_lock(void *ctx)
{
    (void)ctx;
}

akn_err_t akn_event_init(void)
{
    if (s_ready) {
        return AKN_ERR_STATE;
    }
    akn_err_t err = akn_event_core_init(&s_bus, s_storage, CONFIG_AKN_EVENT_QUEUE_LEN,
                                            (akn_lock_t){no_lock, no_lock, NULL});
    s_ready = err == AKN_OK;
    return err;
}

akn_err_t akn_event_publish(const akn_event_t *e)
{
    return s_ready ? akn_event_core_publish(&s_bus, e) : AKN_ERR_STATE;
}

akn_err_t akn_event_subscribe(uint32_t type_mask, akn_event_handler_t fn, void *ctx)
{
    return s_ready ? akn_event_core_subscribe(&s_bus, type_mask, fn, ctx) : AKN_ERR_STATE;
}

size_t akn_event_dispatch(uint32_t max_events)
{
    return s_ready ? akn_event_core_dispatch(&s_bus, max_events) : 0;
}

akn_err_t akn_event_wait(uint32_t timeout_ms)
{
    (void)timeout_ms;
    if (!s_ready) {
        return AKN_ERR_STATE;
    }
    return s_bus.count > 0 ? AKN_OK : AKN_ERR_TIMEOUT;
}

akn_err_t akn_event_stats(akn_event_stats_t *out)
{
    if (!s_ready) {
        return AKN_ERR_STATE;
    }
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = s_bus.stats;
    return AKN_OK;
}
