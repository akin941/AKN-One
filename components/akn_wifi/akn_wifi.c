/*
 * akn_wifi.c — the Wi-Fi analysis service's target port (akn_wifi.h,
 * AKN-1005, ADR-0028; AKN-0004, ADR-0052): binds the pure cores (wifi_svc) to
 * the esp_wifi transport and FreeRTOS, runs the service task, and advances the
 * deterministic channel-hop schedule. The radio is opened lazily by
 * akn_wifi_start() (the analysis app), never at boot, so the emulator never
 * runs the unmodelled RF path. Receive-only; no transmit path exists.
 * Target-only.
 */
#include "akn_wifi.h"

#include <stdatomic.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "sdkconfig.h"
#include "esp_timer.h"
#include "akn_event.h"
#include "akn_log.h"
#include "akn_wifi_transport.h"
#include "wifi_svc.h"

_Static_assert(AKN_WIFI_FRAME_MAX == WIFI_CAPTURE_FRAME_MAX,
               "transport frame bound and capture record bound must agree");

#define WIFI_CORE 0 /* the UI task runs on core 1 */

static wifi_svc_t s_svc;
/* One RX frame for the service task (extram_bss, linker.lf): 2346 B is too
 * large for the task's stack. Only the service task touches it. */
static akn_wifi_rx_frame_t s_rx_frame;
static atomic_bool s_ready;
static atomic_bool s_run;
/* The radio channel last programmed by the service task (starts at 1). */
static uint8_t s_radio_channel = 1u;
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
    for (;;) {
        if (!atomic_load(&s_run)) {
            vTaskDelay(pdMS_TO_TICKS(100));
            continue;
        }
        uint64_t now = (uint64_t)esp_timer_get_time();
        uint8_t channel = 0;
        xSemaphoreTake(s_lock, portMAX_DELAY);
        (void)wifi_svc_advance(&s_svc, now, &channel);
        xSemaphoreGive(s_lock);
        /* Compare with the programmed channel, not the advance return: a frame's
         * timestamp inside on_rx may also have closed a dwell window. */
        if (channel != s_radio_channel) {
            if (akn_wifi_transport_set_channel(channel) == AKN_OK) {
                s_radio_channel = channel;
            }
        }
        if (akn_wifi_transport_rx(&s_rx_frame, CONFIG_AKN_WIFI_POLL_MS)) {
            xSemaphoreTake(s_lock, portMAX_DELAY);
            (void)wifi_svc_on_rx(&s_svc, s_rx_frame.data, s_rx_frame.len, s_rx_frame.wire_len,
                                 s_rx_frame.rssi, s_rx_frame.channel, s_rx_frame.timestamp_us,
                                 s_rx_frame.truncated);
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
    wifi_svc_set_dwell(&s_svc, (uint32_t)CONFIG_AKN_WIFI_HOP_MS * 1000u);
    xSemaphoreGive(s_lock);
    s_radio_channel = 1u; /* akn_wifi_transport_open() tunes to channel 1 */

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

void akn_wifi_pin_channel(uint8_t channel)
{
    if (s_lock == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    wifi_svc_pin_channel(&s_svc, channel);
    xSemaphoreGive(s_lock);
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

void akn_wifi_history_copy(wifi_history_t *out)
{
    if (out == NULL) {
        return;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    *out = s_svc.history;
    xSemaphoreGive(s_lock);
}

uint32_t akn_wifi_capture_visit(wifi_capture_visit_fn fn, void *ctx)
{
    if (fn == NULL) {
        return 0u;
    }
    xSemaphoreTake(s_lock, portMAX_DELAY);
    uint32_t n = capture_ring_visit(&s_svc.frames, fn, ctx);
    xSemaphoreGive(s_lock);
    return n;
}
