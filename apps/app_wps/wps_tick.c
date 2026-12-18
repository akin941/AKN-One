/*
 * wps_tick.c — the WiFi: WPS PIN app's target-only periodic tick source
 * (wps_tick.h, TASKS.md AKN-0034). Publishes AKN_EVT_TICK every 20 ms while
 * a WPS run is active; the app drives akn_wps_air_port_step() from its own
 * UI event handler, so the timer itself touches no radio. Stopped on stop
 * and app exit.
 */
#include "wps_tick.h"

#include "akn_event.h"
#include "esp_timer.h"

#define WPS_TICK_US 20000

static esp_timer_handle_t s_timer;

static void on_tick(void *arg)
{
    (void)arg;
    const akn_event_t tick = {.type = AKN_EVT_TICK};
    (void)akn_event_publish(&tick);
}

akn_err_t wps_tick_start(void)
{
    if (s_timer != NULL) {
        return AKN_OK;
    }
    const esp_timer_create_args_t args = {
        .callback = on_tick,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "wps_tick",
    };
    esp_err_t e = esp_timer_create(&args, &s_timer);
    if (e != ESP_OK) {
        s_timer = NULL;
        return AKN_ERR_NO_MEM;
    }
    e = esp_timer_start_periodic(s_timer, WPS_TICK_US);
    if (e != ESP_OK) {
        (void)esp_timer_delete(s_timer);
        s_timer = NULL;
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

void wps_tick_stop(void)
{
    if (s_timer == NULL) {
        return;
    }
    (void)esp_timer_stop(s_timer);
    (void)esp_timer_delete(s_timer);
    s_timer = NULL;
}
