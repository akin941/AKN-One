/*
 * akn_ble.c — the BLE analysis service's target port (akn_ble.h,
 * AKN-1006, ADR-0028/0029): binds the pure cores (ble_svc) to the NimBLE
 * observer transport and FreeRTOS, and runs the service task. The controller is
 * opened lazily by akn_ble_start() (the analysis app), never at boot, so the
 * emulator never runs the unmodelled BT path. Receive-only. Target-only.
 */
#include "akn_ble.h"

#include <stdatomic.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "akn_ble_transport.h"
#include "akn_event.h"
#include "akn_hal.h"
#include "akn_log.h"

#define BLE_CORE 0 /* the UI task runs on core 1 */

static ble_svc_t s_svc;
static atomic_bool s_ready;
static atomic_bool s_run;
static StackType_t s_stack[CONFIG_AKN_BLE_TASK_STACK / sizeof(StackType_t)];
static StaticTask_t s_tcb;
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock;

static void publish_module(void)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_BLE;
    e.system.arg = AKN_BLE_EVT_MODULE;
    (void)akn_event_publish(&e);
}

static void ble_task(void *arg)
{
    (void)arg;
    uint8_t ad[AKN_BLE_AD_MAX];
    for (;;) {
        if (!atomic_load(&s_run)) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        uint8_t addr[6];
        uint8_t addr_type = 0;
        int8_t rssi = 0;
        size_t n = 0;
        /* false on timeout; a true with n == 0 is a real report with no AD. */
        if (akn_ble_transport_rx(ad, sizeof ad, &n, addr, &addr_type, &rssi,
                                   CONFIG_AKN_BLE_POLL_MS)) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            (void)ble_svc_on_report_at(&s_svc, addr, addr_type, rssi, ad, n,
                                        (uint32_t)(akn_hal_now_us() / 1000u));
            xSemaphoreGive(s_lock);
        }
    }
}

akn_err_t akn_ble_init(void)
{
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    ble_svc_init(&s_svc);
    if (xTaskCreateStaticPinnedToCore(
            ble_task, "akn_ble", (uint32_t)(sizeof s_stack / sizeof s_stack[0]), NULL,
            CONFIG_AKN_BLE_TASK_PRIO, s_stack, &s_tcb, BLE_CORE) == NULL) {
        return AKN_ERR_NO_MEM;
    }
    return AKN_OK;
}

akn_err_t akn_ble_start(void)
{
    if (atomic_load(&s_run)) {
        return AKN_OK;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    ble_svc_init(&s_svc);
    xSemaphoreGive(s_lock);

    akn_err_t err = akn_ble_transport_open();
    if (err != AKN_OK) {
        AKN_LOGW("ble", "controller did not come up");
        atomic_store(&s_ready, false);
        publish_module();
        return err;
    }
    atomic_store(&s_ready, true);
    atomic_store(&s_run, true);
    publish_module();
    return AKN_OK;
}

void akn_ble_stop(void)
{
    if (!atomic_load(&s_run)) {
        return;
    }
    atomic_store(&s_run, false);
    atomic_store(&s_ready, false);
    akn_ble_transport_close();
    publish_module();
}

bool akn_ble_ready(void)
{
    return atomic_load(&s_ready);
}

void akn_ble_devices_copy(ble_svc_t *out)
{
    if (out == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_svc;
    xSemaphoreGive(s_lock);
}
