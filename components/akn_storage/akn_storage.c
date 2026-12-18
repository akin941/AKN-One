/*
 * akn_storage.c — the storage task (akn_storage.h). Target-only; every
 * decision is storage_core.c's (host-tested), this file only performs the
 * actions it returns and reports the state changes.
 *
 * The medium is called only from here, under s_lock (ADR-0018 §4): the card
 * is a device on the shared SPI2 bus, and the ESP-IDF bus lock interleaves
 * its transactions with the display's.
 */
#include "akn_storage.h"
#include <stdatomic.h>
#include <stdbool.h>
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "akn_board.h"
#include "akn_event.h"
#include "akn_log.h"
#include "akn_storage_medium.h"
#include "akn_usb_msc.h"
#include "storage_core.h"
#include "storage_file.h"
#include "storage_log.h"

#define STORAGE_CORE 0 /* the UI task runs on core 1 (ARCHITECTURE §8) */

static StaticTask_t s_tcb;
static StackType_t s_stack[CONFIG_AKN_STORAGE_TASK_STACK / sizeof(StackType_t)];
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock;
static TaskHandle_t s_task;
static storage_core_t s_core; /* guarded by s_lock */
static atomic_int s_state = AKN_STORAGE_NOT_FITTED;
static atomic_bool s_req_eject;
static atomic_bool s_req_mount;
static atomic_bool s_req_export;
static atomic_bool s_req_export_stop;
static atomic_int s_export_result = AKN_OK;
static atomic_bool s_io_error;
static uint32_t s_next_flush_ms; /* storage task only */
static bool s_was_mounted;       /* storage task only */
static portMUX_TYPE s_space_lock = portMUX_INITIALIZER_UNLOCKED;
static akn_medium_space_t s_space; /* cached at mount, under s_space_lock */

static uint32_t now_ms(void)
{
    return (uint32_t)(esp_timer_get_time() / 1000);
}

static void publish(akn_storage_state_t state)
{
    atomic_store(&s_state, (int)state);
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_STORAGE;
    e.system.arg = (int32_t)state;
    (void)akn_event_publish(&e);
}

/* One line per state change (TASKS.md AKN-0201 log contract). */
static void report(akn_storage_state_t state, akn_err_t last)
{
    akn_medium_space_t space = {0};
    switch (state) {
        case AKN_STORAGE_MOUNTED:
            (void)akn_storage_medium_space(&space);
            portENTER_CRITICAL(&s_space_lock);
            s_space = space;
            portEXIT_CRITICAL(&s_space_lock);
            AKN_LOGI("storage", "mounted %s total=%u free=%u", akn_storage_medium_name(),
                       (unsigned)(space.total_bytes / 1024u), (unsigned)(space.free_bytes / 1024u));
            storage_log_on_mount();
            uint32_t swept = 0;
            akn_err_t prep = storage_files_prepare(&swept);
            if (prep != AKN_OK) {
                AKN_LOGW("storage", "cannot prepare directories: %s", akn_err_str(prep));
            } else if (swept > 0) {
                AKN_LOGI("storage", "swept %u tmp", (unsigned)swept);
            }
            break;
        case AKN_STORAGE_ABSENT:
            AKN_LOGI("storage", "no card");
            break;
        case AKN_STORAGE_UNUSABLE:
            AKN_LOGW("storage", "unusable card: %s", akn_err_str(last));
            break;
        case AKN_STORAGE_REMOVED:
            AKN_LOGW("storage", "card removed");
            break;
        case AKN_STORAGE_EJECTED:
            AKN_LOGI("storage", "ejected log=%u", (unsigned)storage_log_written());
            break;
        case AKN_STORAGE_EXPORTED:
            AKN_LOGI("storage", "usb export active");
            break;
        case AKN_STORAGE_NOT_FITTED:
            AKN_LOGI("storage", "%s", akn_storage_state_str(state));
            break;
    }
    publish(state);
}

/* ---- the file helpers' environment (storage_file.h) ------------------ */

static void env_lock(void *ctx)
{
    (void)ctx;
    (void)xSemaphoreTake(s_lock, portMAX_DELAY);
}

static void env_unlock(void *ctx)
{
    (void)ctx;
    (void)xSemaphoreGive(s_lock);
}

static bool env_mounted(void *ctx, uint32_t *generation)
{
    (void)ctx;
    *generation = s_core.generation;
    return s_core.state == AKN_STORAGE_MOUNTED;
}

/* Under the lock: the volume is in the USB host's hands (AKN-0003). */
static bool env_exported(void *ctx)
{
    (void)ctx;
    return s_core.state == AKN_STORAGE_EXPORTED;
}

/* Called by a helper (any task) under the lock: probe at once. The storage task
 * itself can hit an I/O error during the first mount, before the create call
 * has stored its handle; the next run iteration still picks up s_io_error. */
static void env_io_error(void *ctx)
{
    (void)ctx;
    atomic_store(&s_io_error, true);
    if (s_task != NULL) {
        xTaskNotifyGive(s_task);
    }
}

/* Runs one input through the core and every action that follows from it. */
static void run(storage_input_t in, akn_err_t result)
{
    storage_step_t step = storage_core_step(&s_core, in, result, now_ms());
    for (;;) {
        if (step.changed) {
            report(s_core.state, result);
        }
        switch (step.action) {
            case STORAGE_ACT_TRY_MOUNT:
                result = akn_storage_medium_mount(AKN_STORAGE_ROOT, STORAGE_FILE_SLOTS);
                step = storage_core_step(&s_core, STORAGE_IN_MOUNT_RESULT, result, now_ms());
                continue;
            case STORAGE_ACT_PROBE:
                result = akn_storage_medium_probe();
                step = storage_core_step(&s_core, STORAGE_IN_PROBE_RESULT, result, now_ms());
                continue;
            case STORAGE_ACT_PRESENT_CHECK:
                result = akn_storage_medium_present();
                step = storage_core_step(&s_core, STORAGE_IN_PRESENT_RESULT, result, now_ms());
                continue;
            case STORAGE_ACT_UNMOUNT:
                storage_files_invalidate(); /* every open handle goes stale first */
                akn_storage_medium_unmount();
                break;
            case STORAGE_ACT_EXPORT:
                storage_files_invalidate(); /* every open handle goes stale first */
                akn_storage_medium_unmount();
                result = akn_usb_msc_export(AKN_USB_MSC_VOLUME_STORAGE);
                atomic_store(&s_export_result, (int)result);
                if (result != AKN_OK) {
                    AKN_LOGW("storage", "export failed: %s", akn_err_str(result));
                }
                step = storage_core_step(&s_core, STORAGE_IN_EXPORT_RESULT, result, now_ms());
                continue;
            case STORAGE_ACT_UNEXPORT:
                akn_usb_msc_release(); /* always succeeds; the remount follows as TRY_MOUNT */
                step = storage_core_step(&s_core, STORAGE_IN_UNEXPORT_RESULT, AKN_OK, now_ms());
                continue;
            case STORAGE_ACT_NONE:
                break;
        }
        return;
    }
}

/* Outside the lock (the helpers take it per call): drain the capture ring
 * into the log file. The writer logs nothing itself; its first write after a
 * mount is announced here, once. */
static void flush_log(void)
{
    bool first = false;
    if (akn_storage_state() == AKN_STORAGE_MOUNTED && storage_log_flush(&first) == AKN_OK &&
        first) {
        AKN_LOGI("storage", "logging to logs/akn.log");
    }
}

static void storage_task(void *arg)
{
    (void)arg;
    for (;;) {
        /* Due, or an eject is waiting: the log goes out first, so an eject
         * never loses buffered lines and the writer holds no file. */
        if (atomic_load(&s_req_eject) || atomic_load(&s_req_export) ||
            (int32_t)(now_ms() - s_next_flush_ms) >= 0) {
            flush_log();
            s_next_flush_ms = now_ms() + CONFIG_AKN_STORAGE_LOG_FLUSH_MS;
        }
        (void)xSemaphoreTake(s_lock, portMAX_DELAY);
        if (atomic_exchange(&s_req_eject, false)) {
            uint32_t open = storage_files_open_count();
            if (open > 0 && s_core.state == AKN_STORAGE_MOUNTED) {
                AKN_LOGW("storage", "eject refused: %u open", (unsigned)open);
                publish(s_core.state); /* unchanged: lets the UI say so */
            } else {
                run(STORAGE_IN_REQ_EJECT, AKN_OK);
            }
        }
        if (atomic_exchange(&s_req_mount, false)) {
            run(STORAGE_IN_REQ_MOUNT, AKN_OK);
        }
        if (atomic_exchange(&s_req_export, false)) {
            akn_err_t check = storage_core_export_check(
                s_core.state, akn_storage_medium_is_internal_flash(), storage_files_open_count());
            if (check != AKN_OK) {
                atomic_store(&s_export_result, (int)check);
                AKN_LOGW("storage", "export refused: %s", akn_err_str(check));
                publish(s_core.state); /* unchanged: lets the UI say so */
            } else {
                run(STORAGE_IN_REQ_EXPORT, AKN_OK);
            }
        }
        if (atomic_exchange(&s_req_export_stop, false)) {
            run(STORAGE_IN_REQ_EXPORT_STOP, AKN_OK);
        }
        if (atomic_exchange(&s_io_error, false)) {
            run(STORAGE_IN_IO_ERROR, AKN_OK);
        }
        run(STORAGE_IN_TICK, AKN_OK);
        /* NOTE: a fresh mount flushes the lines buffered since boot at once, not a whole flush
         * period later: they reach the card sooner, and the card's first write (wear levelling
         * takes a sector buffer for it) is not left to fall on the diagnostics' periodic heap
         * sample, which is on the same 10 s period (found by AKN-1302's soaks). */
        bool mounted = s_core.state == AKN_STORAGE_MOUNTED;
        if (mounted && !s_was_mounted) {
            s_next_flush_ms = now_ms();
        }
        s_was_mounted = mounted;
        uint32_t wait = storage_core_wait_ms(&s_core, now_ms());
        uint32_t to_flush = s_next_flush_ms - now_ms();
        if (s_core.state == AKN_STORAGE_MOUNTED && (int32_t)to_flush >= 0 && to_flush < wait) {
            wait = to_flush;
        }
        (void)xSemaphoreGive(s_lock);
        TickType_t ticks = wait == UINT32_MAX ? portMAX_DELAY : pdMS_TO_TICKS(wait);
        (void)ulTaskNotifyTake(pdTRUE, ticks);
    }
}

akn_err_t akn_storage_init(void)
{
    if (s_lock != NULL) {
        return AKN_ERR_STATE;
    }
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    bool fitted = akn_board_pins()->sd_cs >= 0 || CONFIG_AKN_STORAGE_INTERNAL_FLASH != 0;
    storage_timing_t timing = {CONFIG_AKN_STORAGE_RETRY_MS, CONFIG_AKN_STORAGE_PROBE_MS};
    storage_core_init(&s_core, fitted, timing, now_ms());
    const storage_env_t env = {
        .io = &storage_io_posix,
        .root = AKN_STORAGE_ROOT,
        .lock = env_lock,
        .unlock = env_unlock,
        .mounted = env_mounted,
        .io_error = env_io_error,
        .exported = env_exported,
    };
    storage_files_init(&env);
    storage_log_init(CONFIG_AKN_LOG_RING_BYTES > 0 ? akn_log_ring_take : NULL,
                     (uint32_t)CONFIG_AKN_STORAGE_LOG_FILE_KB * 1024u,
                     CONFIG_AKN_STORAGE_LOG_FILES);
    if (!fitted) {
        report(AKN_STORAGE_NOT_FITTED, AKN_OK);
        return AKN_OK;
    }
    s_task = xTaskCreateStaticPinnedToCore(
        storage_task, "akn_storage", (uint32_t)(sizeof s_stack / sizeof s_stack[0]), NULL,
        CONFIG_AKN_STORAGE_TASK_PRIO, s_stack, &s_tcb, STORAGE_CORE);
    return s_task != NULL ? AKN_OK : AKN_ERR_NO_MEM;
}

static akn_err_t request(atomic_bool *flag)
{
    if (s_task == NULL) {
        return AKN_ERR_STATE;
    }
    atomic_store(flag, true);
    xTaskNotifyGive(s_task);
    return AKN_OK;
}

akn_err_t akn_storage_request_eject(void)
{
    return request(&s_req_eject);
}

akn_err_t akn_storage_request_mount(void)
{
    return request(&s_req_mount);
}

akn_err_t akn_storage_request_export(void)
{
    if (s_task == NULL) {
        return AKN_ERR_STATE;
    }
    atomic_store(&s_export_result, (int)AKN_OK);
    atomic_store(&s_req_export, true);
    xTaskNotifyGive(s_task);
    return AKN_OK;
}

akn_err_t akn_storage_request_export_stop(void)
{
    return request(&s_req_export_stop);
}

akn_err_t akn_storage_export_result(void)
{
    return (akn_err_t)atomic_load(&s_export_result);
}

akn_storage_state_t akn_storage_state(void)
{
    return (akn_storage_state_t)atomic_load(&s_state);
}

akn_err_t akn_storage_space(akn_medium_space_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (akn_storage_state() != AKN_STORAGE_MOUNTED) {
        return AKN_ERR_STATE;
    }
    portENTER_CRITICAL(&s_space_lock);
    *out = s_space;
    portEXIT_CRITICAL(&s_space_lock);
    return AKN_OK;
}
