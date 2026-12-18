/*
 * node_tick.c — the Node: Link app's target-only periodic tick source
 * (node_tick.h, TASKS.md AKN-0030). Publishes AKN_EVT_TICK every 100 ms while
 * the app is open; the app drives the pure link core and RX polling from its
 * own UI event handler, so the timer itself sends nothing. Started on app
 * start, stopped on app exit.
 */
#include "node_tick.h"

#include "akn_event.h"
#include "esp_timer.h"

#define NODE_TICK_US 100000

static esp_timer_handle_t s_timer;

static void on_tick(void *arg)
{
    (void)arg;
    const akn_event_t tick = {.type = AKN_EVT_TICK};
    (void)akn_event_publish(&tick);
}

akn_err_t node_tick_start(void)
{
    if (s_timer != NULL) {
        return AKN_OK;
    }
    const esp_timer_create_args_t args = {
        .callback = on_tick,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "node_tick",
    };
    esp_err_t e = esp_timer_create(&args, &s_timer);
    if (e != ESP_OK) {
        s_timer = NULL;
        return AKN_ERR_NO_MEM;
    }
    e = esp_timer_start_periodic(s_timer, NODE_TICK_US);
    if (e != ESP_OK) {
        (void)esp_timer_delete(s_timer);
        s_timer = NULL;
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

void node_tick_stop(void)
{
    if (s_timer == NULL) {
        return;
    }
    (void)esp_timer_stop(s_timer);
    (void)esp_timer_delete(s_timer);
    s_timer = NULL;
}
