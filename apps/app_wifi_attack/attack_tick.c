/*
 * attack_tick.c — the deauth app's target-only periodic tick source
 * (attack_tick.h, TASKS.md AKN-0006, ADR-0057). Publishes AKN_EVT_TICK from
 * an esp_timer task callback every 20 ms while an attack runs; the app
 * drives deauth_ctrl_tick() from its own UI event handler, so the timer
 * itself sends nothing and is started only after explicit confirmation,
 * stopped on stop and on app exit.
 */
#include "attack_tick.h"

#include "esp_timer.h"
#include "akn_event.h"

#define ATTACK_TICK_US 20000

static esp_timer_handle_t s_timer;

static void on_tick(void *arg)
{
    (void)arg;
    const akn_event_t tick = {.type = AKN_EVT_TICK};
    (void)akn_event_publish(&tick);
}

akn_err_t attack_tick_start(void)
{
    if (s_timer != NULL) {
        return AKN_OK;
    }
    const esp_timer_create_args_t args = {
        .callback = on_tick,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "deauth_tick",
    };
    esp_err_t e = esp_timer_create(&args, &s_timer);
    if (e != ESP_OK) {
        s_timer = NULL;
        return AKN_ERR_NO_MEM;
    }
    e = esp_timer_start_periodic(s_timer, ATTACK_TICK_US);
    if (e != ESP_OK) {
        (void)esp_timer_delete(s_timer);
        s_timer = NULL;
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

void attack_tick_stop(void)
{
    if (s_timer == NULL) {
        return;
    }
    (void)esp_timer_stop(s_timer);
    (void)esp_timer_delete(s_timer);
    s_timer = NULL;
}
