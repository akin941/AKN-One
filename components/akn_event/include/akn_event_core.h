/*
 * akn_event_core.h — L2 core: the event bus as a pure data structure
 * (ARCHITECTURE.md §6.3, TASKS.md AKN-0009).
 *
 * A fixed-capacity ring of akn_event_t in caller-provided storage, plus
 * a table of up to AKN_EVENT_CORE_MAX_SUBS subscribers, each with a type
 * mask. No allocation, no OS: every operation brackets its access to the
 * bus with the injected lock, and the lock is never held while a handler
 * runs — so a handler may publish or subscribe even when the lock is a
 * non-recursive mutex. Host tests inject a no-op lock.
 *
 * akn_event_handler_t and akn_event_stats_t are declared in
 * akn_event.h, which the global bus's API (AKN-0010) shares.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_event.h"

#define AKN_EVENT_CORE_MAX_SUBS 8

/* Both functions are required; ctx is passed through untouched. */
typedef struct {
    void (*lock)(void *ctx);
    void (*unlock)(void *ctx);
    void *ctx;
} akn_lock_t;

typedef struct {
    uint32_t mask;
    akn_event_handler_t fn;
    void *ctx;
} akn_event_sub_t;

/*
 * Caller-allocated (it must be a complete type for that), but every field
 * is private to akn_event_core.c except `stats`, which the bus owner may
 * read while holding the lock it injected.
 */
typedef struct {
    akn_event_t *storage;
    size_t capacity;
    size_t head;  /* index of the oldest queued event */
    size_t count; /* queued events */
    akn_lock_t lock;
    akn_event_sub_t subs[AKN_EVENT_CORE_MAX_SUBS];
    size_t sub_count;
    bool dispatching;
    akn_event_stats_t stats;
} akn_event_core_t;

/*
 * Prepares `bus` to use storage[0 .. capacity-1] as its ring: empty, no
 * subscribers, stats zeroed. Calling it again resets the bus the same way.
 * AKN_ERR_INVALID_ARG if bus or storage is NULL, capacity is 0, or either
 * lock function is NULL.
 */
akn_err_t akn_event_core_init(akn_event_core_t *bus, akn_event_t *storage, size_t capacity,
                                  akn_lock_t lock);

/*
 * Copies *e onto the ring. If the ring is full, the oldest queued event is
 * discarded and stats.dropped incremented — the new event is still
 * accepted and AKN_OK returned. AKN_ERR_INVALID_ARG (bus unchanged) if
 * bus or e is NULL, or e->type is not AKN_EVT_NONE < type <=
 * AKN_EVT_TYPE_LAST.
 */
akn_err_t akn_event_core_publish(akn_event_core_t *bus, const akn_event_t *e);

/*
 * Delivers up to max_events queued events, oldest first. Each event goes
 * to every subscriber whose mask has its bit, in subscription order; an
 * event no one subscribes to is still consumed. Only events already queued
 * when dispatch() starts are eligible: anything published during the call
 * (from a handler or elsewhere) waits for the next call. A subscriber
 * added during the call receives events from the next one dequeued
 * onwards. Never recurses: a dispatch() started while another is running
 * on the same bus returns 0 and delivers nothing.
 *
 * Returns the number of events consumed — 0 for a NULL bus, an empty ring
 * or max_events == 0.
 */
size_t akn_event_core_dispatch(akn_event_core_t *bus, uint32_t max_events);

/*
 * Adds fn (with ctx) for every event type whose bit is set in type_mask
 * (see AKN_EVT_MASK). AKN_ERR_INVALID_ARG if bus or fn is NULL or
 * type_mask is 0; AKN_ERR_NO_MEM if all AKN_EVENT_CORE_MAX_SUBS slots
 * are taken.
 */
akn_err_t akn_event_core_subscribe(akn_event_core_t *bus, uint32_t type_mask,
                                       akn_event_handler_t fn, void *ctx);
