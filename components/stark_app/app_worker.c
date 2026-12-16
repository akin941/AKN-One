/*
 * app_worker.c — the running app's background worker (stark_app.h,
 * TASKS.md STARK-0108). Target-only: one static FreeRTOS task slot.
 *
 * The slot is reused only once FreeRTOS no longer owns it: the wrapper
 * signals completion and then suspends itself, and the joiner deletes the
 * task only after seeing it suspended (or, past the join timeout, deletes it
 * wherever it is and waits for the deletion to finish).
 */
#include <stdatomic.h>
#include "app_internal.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "stark_event.h"
#include "stark_log.h"

#define WORKER_CORE 0 /* the UI task runs on core 1 (ARCHITECTURE §8) */

static StaticTask_t s_tcb;
static StackType_t s_stack[CONFIG_STARK_APP_WORKER_STACK / sizeof(StackType_t)];
static StaticSemaphore_t s_done_buf;
static SemaphoreHandle_t s_done;
static TaskHandle_t s_task;
static atomic_bool s_stop;
static stark_app_worker_fn s_fn;
static void *s_ctx;
static atomic_uint_least32_t s_join_timeouts;
static atomic_bool s_busy; /* a start was announced and its end not yet */

/* Announces the end of the worker once, whichever way it ended (returned or deleted). */
static void announce_end(void)
{
    if (atomic_exchange(&s_busy, false)) {
        stark_event_t e = {.type = STARK_EVT_SYSTEM};
        e.system.id = STARK_SYS_APP_WORKER;
        e.system.arg = 0;
        (void)stark_event_publish(&e);
    }
}

static void wrapper(void *arg)
{
    (void)arg;
    s_fn(s_ctx);
    announce_end();
    (void)xSemaphoreGive(s_done);
    vTaskSuspend(NULL); /* the joiner deletes a suspended task: safe to reuse */
}

static void wait_state(eTaskState state);

stark_err_t stark_app_worker_start(stark_app_worker_fn fn, void *ctx)
{
    if (fn == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    if (!app_manager_running()) {
        return STARK_ERR_STATE;
    }
    if (s_task != NULL) {
        /* A worker that has already returned only waits to be reaped (its
         * app is still running): reap it now so the app can start another
         * (STARK-0203's write test runs more than once per launch). */
        if (xSemaphoreTake(s_done, 0) != pdTRUE) {
            return STARK_ERR_BUSY;
        }
        wait_state(eSuspended);
        vTaskDelete(s_task);
        s_task = NULL;
    }
    if (s_done == NULL) {
        s_done = xSemaphoreCreateBinaryStatic(&s_done_buf);
    }
    (void)xSemaphoreTake(s_done, 0); /* no stale token */
    atomic_store(&s_stop, false);
    s_fn = fn;
    s_ctx = ctx;
    /* NOTE: the start is announced before the task exists, so a worker that returns at once
     * still finds s_busy set and announces its end: exactly one end per start (the power
     * service counts them, ADR-0038 §4). */
    atomic_store(&s_busy, true);
    stark_event_t e = {.type = STARK_EVT_SYSTEM};
    e.system.id = STARK_SYS_APP_WORKER;
    e.system.arg = 1;
    (void)stark_event_publish(&e);
    s_task = xTaskCreateStaticPinnedToCore(
        wrapper, "app_worker", (uint32_t)(sizeof s_stack / sizeof s_stack[0]), NULL,
        CONFIG_STARK_APP_WORKER_PRIO, s_stack, &s_tcb, WORKER_CORE);
    if (s_task == NULL) {
        announce_end();
        return STARK_ERR_NO_MEM;
    }
    return STARK_OK;
}

bool stark_app_worker_should_stop(void)
{
    return atomic_load(&s_stop);
}

uint32_t stark_app_worker_join_timeouts(void)
{
    return atomic_load(&s_join_timeouts);
}

/* Waits (bounded) until the task is in `state` or gone. */
static void wait_state(eTaskState state)
{
    for (int i = 0; i < 100; i++) {
        eTaskState now = eTaskGetState(s_task);
        if (now == state || now == eDeleted || now == eInvalid) {
            return;
        }
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

void app_worker_join(const char *app_id)
{
    if (s_task == NULL) {
        return;
    }
    atomic_store(&s_stop, true);
    if (xSemaphoreTake(s_done, pdMS_TO_TICKS(CONFIG_STARK_APP_WORKER_JOIN_MS)) == pdTRUE) {
        wait_state(eSuspended); /* between the give and the self-suspend */
        vTaskDelete(s_task);
        STARK_LOGI("app", "worker %s joined", app_id);
    } else {
        atomic_fetch_add(&s_join_timeouts, 1u);
        STARK_LOGE("app", "worker %s join timeout", app_id);
        vTaskDelete(s_task); /* a contract violation: the worker ignored should_stop */
        wait_state(eDeleted);
        announce_end();
    }
    s_task = NULL;
}
