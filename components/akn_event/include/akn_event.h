/*
 * akn_event.h — the event type every producer and consumer shares, and
 * the one global bus they use (ARCHITECTURE.md §6.3).
 *
 * No ESP-IDF or FreeRTOS types appear here, so the header stays
 * host-includable; the global bus itself is implemented only on target
 * (akn_event.c, TASKS.md AKN-0010). The bus data structure it wraps is
 * the pure core in akn_event_core.h.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

typedef enum {
    AKN_EVT_NONE = 0,
    AKN_EVT_KEY,         /* payload: key */
    AKN_EVT_TICK,        /* periodic, from UI loop */
    AKN_EVT_APP_REQUEST, /* launch/exit requests */
    AKN_EVT_SYSTEM,      /* low battery, sd inserted, module attached … */
} akn_evt_type_t;

/* The last valid event type. Update it when a type is appended — the bus
 * rejects anything outside AKN_EVT_NONE < type <= AKN_EVT_TYPE_LAST. */
#define AKN_EVT_TYPE_LAST  AKN_EVT_SYSTEM

/* Subscriber type-mask bit for one event type: one bit per type, so a
 * subscriber to KEY and SYSTEM passes
 * AKN_EVT_MASK(AKN_EVT_KEY) | AKN_EVT_MASK(AKN_EVT_SYSTEM). */
#define AKN_EVT_MASK(type) (UINT32_C(1) << (uint32_t)(type))

_Static_assert(AKN_EVT_TYPE_LAST < 32, "subscriber type masks are uint32_t");

/*
 * Plain value type: the bus copies it in on publish and hands handlers a
 * copy, so it carries no pointers and has no ownership rules. Only the
 * union member matching `type` is meaningful; AKN_EVT_TICK has no
 * payload. `ts_us` is the producer's to set — the core never reads or
 * writes it; akn_event_publish() stamps it when left zero.
 */
typedef struct {
    akn_evt_type_t type;
    uint64_t ts_us;
    union {
        struct {
            uint8_t key;
            uint8_t action;
            uint8_t repeat;
        } key;
        struct {
            uint32_t id;
            int32_t arg;
        } app;
        struct {
            uint32_t id;
            int32_t arg;
        } system;
    };
} akn_event_t;

/* `e` points at a copy owned by dispatch(), valid only for the call. */
typedef void (*akn_event_handler_t)(const akn_event_t *e, void *ctx);

typedef struct {
    uint32_t published; /* events accepted by publish(), dropped ones included */
    uint32_t dropped;   /* oldest events discarded because the ring was full */
    uint32_t max_depth; /* high-water mark of queued events */
} akn_event_stats_t;

/* ---- The global bus (AKN-0010) -----------------------------------------
 *
 * One bus for the whole firmware: static storage for
 * CONFIG_AKN_EVENT_QUEUE_LEN events, a FreeRTOS mutex injected into the
 * core as its lock, and a binary semaphore that publish() gives and wait()
 * takes. Ordering, overflow, handler and dispatch semantics are exactly
 * the core's (akn_event_core.h): handlers run on the dispatching task
 * with the mutex released, so they may publish or subscribe.
 *
 * Producers: any number of tasks may publish concurrently. Consumer:
 * exactly one task (the UI task) calls akn_event_wait() and
 * akn_event_dispatch(); a second consumer is not supported, and neither
 * may be called from inside a handler.
 *
 * Task context only — including esp_timer callbacks created with the
 * default ESP_TIMER_TASK dispatch method, which run in the esp_timer task;
 * never ESP_TIMER_ISR callbacks or any other ISR. V0 has no ISR producer
 * (TASKS.md AKN-0010). Before akn_event_init(), every call returns
 * AKN_ERR_STATE (dispatch() returns 0) and touches nothing.
 */

/*
 * Creates the bus. Call once, from app_main(), before any task that uses
 * the bus starts — it is not itself thread-safe. Allocates nothing: the
 * mutex and semaphore are static FreeRTOS objects. AKN_ERR_STATE if
 * already initialised.
 */
akn_err_t akn_event_init(void);

/*
 * Publishes a copy of *e — with ts_us set from akn_hal_now_us() if the
 * caller left it 0; a non-zero ts_us is kept as given — then wakes
 * akn_event_wait(). Errors as akn_event_core_publish().
 */
akn_err_t akn_event_publish(const akn_event_t *e);

/* As akn_event_core_subscribe(), on the global bus: AKN_OK,
 * AKN_ERR_INVALID_ARG, or AKN_ERR_NO_MEM when all 8 slots are taken. */
akn_err_t akn_event_subscribe(uint32_t type_mask, akn_event_handler_t fn, void *ctx);

/* As akn_event_core_dispatch(), on the global bus, run by the consumer
 * task: delivers up to max_events events queued before the call and
 * returns how many it consumed. */
size_t akn_event_dispatch(uint32_t max_events);

/*
 * Returns AKN_OK as soon as the bus holds at least one event not yet
 * dispatched — at once if one is already queued, including one a handler
 * published during the previous dispatch — otherwise blocks until one is
 * published. AKN_ERR_TIMEOUT if none arrives within timeout_ms (0 polls
 * without blocking). AKN_OK therefore always means dispatch() has work;
 * an empty bus never reports it. Timeouts have FreeRTOS tick granularity
 * (1 ms at CONFIG_FREERTOS_HZ=1000) and every value is finite: there is
 * no wait-forever.
 */
akn_err_t akn_event_wait(uint32_t timeout_ms);

/* Copies the core's counters into *out, taken under the bus mutex so the
 * three fields are mutually consistent. AKN_ERR_INVALID_ARG if out is
 * NULL. */
akn_err_t akn_event_stats(akn_event_stats_t *out);
