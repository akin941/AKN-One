/*
 * portal_tick.c — the evil-twin app's target-only periodic tick source
 * (portal_tick.h, TASKS.md AKN-0008, ADR-0059). Publishes AKN_EVT_TICK from
 * an esp_timer task callback every 500 ms while the AP run is active; the app
 * polls the AP client count and store state from its UI event handler, so the
 * timer itself touches no radio or storage and is started only after explicit
 * confirmation, stopped on stop and on app exit.
 */
#include "portal_tick.h"

#include "esp_timer.h"
#include "akn_event.h"

#define PORTAL_TICK_US 500000

static esp_timer_handle_t s_timer;

static void on_tick(void *arg)
{
    (void)arg;
    const akn_event_t tick = {.type = AKN_EVT_TICK};
    (void)akn_event_publish(&tick);
}

akn_err_t portal_tick_start(void)
{
    if (s_timer != NULL) {
        return AKN_OK;
    }
    const esp_timer_create_args_t args = {
        .callback = on_tick,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "portal_tick",
    };
    esp_err_t e = esp_timer_create(&args, &s_timer);
    if (e != ESP_OK) {
        s_timer = NULL;
        return AKN_ERR_NO_MEM;
    }
    e = esp_timer_start_periodic(s_timer, PORTAL_TICK_US);
    if (e != ESP_OK) {
        (void)esp_timer_delete(s_timer);
        s_timer = NULL;
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

void portal_tick_stop(void)
{
    if (s_timer == NULL) {
        return;
    }
    (void)esp_timer_stop(s_timer);
    (void)esp_timer_delete(s_timer);
    s_timer = NULL;
}
