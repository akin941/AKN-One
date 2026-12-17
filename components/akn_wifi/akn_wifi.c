/*
 * akn_wifi.c — the Wi-Fi analysis service's target port (akn_wifi.h,
 * AKN-1005, ADR-0028): binds the pure cores (wifi_svc) to the esp_wifi
 * transport and FreeRTOS, and runs the service task. The radio is opened lazily
 * by akn_wifi_start() (the analysis app), never at boot, so the emulator never
 * runs the unmodelled RF path. Receive-only; no transmit path exists. Target-only.
 */
#include "akn_wifi.h"

#include <stdatomic.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "akn_event.h"
#include "akn_log.h"
#include "akn_wifi_transport.h"
#include "wifi_svc.h"

#define WIFI_CORE 0 /* the UI task runs on core 1 */

static wifi_svc_t s_svc;
static atomic_bool s_ready;
static atomic_bool s_run;
static StackType_t s_stack[CONFIG_AKN_WIFI_TASK_STACK / sizeof(StackType_t)];
static StaticTask_t s_tcb;
static StaticSemaphore_t s_lock_buf;
static SemaphoreHandle_t s_lock;

static void publish_module(void)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_WIFI;
    e.system.arg = AKN_WIFI_EVT_MODULE;
    (void)akn_event_publish(&e);
}

static void wifi_task(void *arg)
{
    (void)arg;
    uint8_t buf[AKN_WIFI_FRAME_MAX];
    for (;;) {
        if (!atomic_load(&s_run)) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        int8_t rssi = 0;
        uint8_t channel = 0;
        size_t n =
            akn_wifi_transport_rx(buf, sizeof buf, &rssi, &channel, CONFIG_AKN_WIFI_POLL_MS);
        if (n > 0u) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            (void)wifi_svc_on_frame(&s_svc, buf, n, rssi, channel);
            xSemaphoreGive(s_lock);
        }
    }
}

akn_err_t akn_wifi_init(void)
{
    s_lock = xSemaphoreCreateMutexStatic(&s_lock_buf);
    wifi_svc_init(&s_svc);
    if (xTaskCreateStaticPinnedToCore(
            wifi_task, "akn_wifi", (uint32_t)(sizeof s_stack / sizeof s_stack[0]), NULL,
            CONFIG_AKN_WIFI_TASK_PRIO, s_stack, &s_tcb, WIFI_CORE) == NULL) {
        return AKN_ERR_NO_MEM;
    }
    return AKN_OK;
}

akn_err_t akn_wifi_start(void)
{
    if (atomic_load(&s_run)) {
        return AKN_OK;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    wifi_svc_init(&s_svc);
    xSemaphoreGive(s_lock);

    akn_err_t err = akn_wifi_transport_open();
    if (err != AKN_OK) {
        AKN_LOGW("wifi", "radio did not come up");
        atomic_store(&s_ready, false);
        publish_module();
        return err;
    }
    atomic_store(&s_ready, true);
    atomic_store(&s_run, true);
    publish_module();
    return AKN_OK;
}

void akn_wifi_stop(void)
{
    if (!atomic_load(&s_run)) {
        return;
    }
    atomic_store(&s_run, false);
    atomic_store(&s_ready, false);
    akn_wifi_transport_close();
    publish_module();
}

bool akn_wifi_ready(void)
{
    return atomic_load(&s_ready);
}

void akn_wifi_survey_copy(wifi_survey_t *out)
{
    if (out == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_svc.survey;
    xSemaphoreGive(s_lock);
}

void akn_wifi_capture_copy(wifi_capture_t *out)
{
    if (out == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_svc.capture;
    xSemaphoreGive(s_lock);
}
