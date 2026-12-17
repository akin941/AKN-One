/*
 * akn_event_core.c — pure event bus core (TASKS.md AKN-0009).
 *
 * Includes nothing but its own headers (AKN-0009 AC #2): no ESP-IDF, no
 * FreeRTOS, no allocation. All shared state is touched only between
 * bus->lock.lock() and bus->lock.unlock(); handlers always run unlocked.
 */
#include "akn_event_core.h"

static bool type_valid(akn_evt_type_t type)
{
    uint32_t t = (uint32_t)type;
    return t > (uint32_t)AKN_EVT_NONE && t <= (uint32_t)AKN_EVT_TYPE_LAST;
}

static void bus_lock(akn_event_core_t *bus)
{
    bus->lock.lock(bus->lock.ctx);
}

static void bus_unlock(akn_event_core_t *bus)
{
    bus->lock.unlock(bus->lock.ctx);
}

akn_err_t akn_event_core_init(akn_event_core_t *bus, akn_event_t *storage, size_t capacity,
                                  akn_lock_t lock)
{
    if (bus == NULL || storage == NULL || capacity == 0 || lock.lock == NULL ||
        lock.unlock == NULL) {
        return AKN_ERR_INVALID_ARG;
    }

    *bus = (akn_event_core_t){
        .storage = storage,
        .capacity = capacity,
        .lock = lock,
    };
    return AKN_OK;
}

akn_err_t akn_event_core_publish(akn_event_core_t *bus, const akn_event_t *e)
{
    if (bus == NULL || e == NULL || !type_valid(e->type)) {
        return AKN_ERR_INVALID_ARG;
    }

    bus_lock(bus);
    if (bus->count == bus->capacity) {
        /* Full: drop the oldest (ARCHITECTURE.md §6.3), never the new one. */
        bus->head = (bus->head + 1) % bus->capacity;
        bus->count--;
        bus->stats.dropped++;
    }
    bus->storage[(bus->head + bus->count) % bus->capacity] = *e;
    bus->count++;
    bus->stats.published++;
    if (bus->count > bus->stats.max_depth) {
        bus->stats.max_depth = (uint32_t)bus->count;
    }
    bus_unlock(bus);
    return AKN_OK;
}

size_t akn_event_core_dispatch(akn_event_core_t *bus, uint32_t max_events)
{
    if (bus == NULL || max_events == 0) {
        return 0;
    }

    bus_lock(bus);
    if (bus->dispatching) {
        bus_unlock(bus);
        return 0;
    }
    bus->dispatching = true;
    /*
     * NOTE: the ring always holds the most recent `count` publishes, so the
     * newest (published - start) of them arrived after this call began and
     * must wait for the next dispatch(). Counting it this way stays correct
     * when a handler's publishes overflow the ring and push out events that
     * were queued before the call — a plain "count at start" would then
     * deliver the handler's own events in this call.
     */
    const uint32_t start = bus->stats.published;
    bus_unlock(bus);

    size_t delivered = 0;
    bool more = true;
    while (more && delivered < max_events) {
        akn_event_t e = {.type = AKN_EVT_NONE};
        akn_event_sub_t subs[AKN_EVENT_CORE_MAX_SUBS];
        size_t sub_count = 0;

        bus_lock(bus);
        size_t newer = (size_t)(uint32_t)(bus->stats.published - start);
        more = bus->count > newer;
        if (more) {
            e = bus->storage[bus->head];
            bus->head = (bus->head + 1) % bus->capacity;
            bus->count--;
            sub_count = bus->sub_count;
            for (size_t i = 0; i < sub_count; i++) {
                subs[i] = bus->subs[i];
            }
        }
        bus_unlock(bus);

        if (more) {
            uint32_t bit = AKN_EVT_MASK(e.type);
            for (size_t i = 0; i < sub_count; i++) {
                if ((subs[i].mask & bit) != 0) {
                    subs[i].fn(&e, subs[i].ctx);
                }
            }
            delivered++;
        }
    }

    bus_lock(bus);
    bus->dispatching = false;
    bus_unlock(bus);
    return delivered;
}

akn_err_t akn_event_core_subscribe(akn_event_core_t *bus, uint32_t type_mask,
                                       akn_event_handler_t fn, void *ctx)
{
    if (bus == NULL || fn == NULL || type_mask == 0) {
        return AKN_ERR_INVALID_ARG;
    }

    akn_err_t err = AKN_ERR_NO_MEM;
    bus_lock(bus);
    if (bus->sub_count < AKN_EVENT_CORE_MAX_SUBS) {
        bus->subs[bus->sub_count] = (akn_event_sub_t){
            .mask = type_mask,
            .fn = fn,
            .ctx = ctx,
        };
        bus->sub_count++;
        err = AKN_OK;
    }
    bus_unlock(bus);
    return err;
}
