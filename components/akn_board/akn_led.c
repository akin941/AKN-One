/*
 * akn_led.c — status LED heartbeat (TASKS.md AKN-0008).
 *
 * Board plumbing, so it lives in akn_board rather than in a service of
 * its own. The pin comes from akn_board_pins()->led_status — this file
 * names no GPIO number.
 *
 * NOTE: akn_board is L0 and akn_hal is L1 (ARCHITECTURE.md §2), so this
 * file cannot call akn_hal_gpio_write() without an upward dependency. It
 * drives the pin through the same ESP-IDF GPIO driver board_devkitc1.c
 * already uses, and relies on akn_board_init() having configured the pin
 * as an output — it does not configure it a second time.
 *
 * Pattern: 1 Hz, 10 % duty — one periodic esp_timer ticking every 100 ms;
 * the LED is on for tick 0 of every 10 and off for the other nine. A short
 * blink rather than a 50 % square wave makes a stuck-on or stuck-off LED
 * obvious.
 */
#include "akn_board.h"
#include <stddef.h>
#include "driver/gpio.h"
#include "esp_err.h"
#include "esp_timer.h"

#define AKN_LED_TICK_US  (100 * 1000) /* 100 ms */
#define AKN_LED_TICKS    10           /* 10 ticks = 1 s period (1 Hz) */
#define AKN_LED_ON_TICKS 1            /* 1 of 10 = 10 % duty */

static esp_timer_handle_t s_timer;
static unsigned s_tick;
static volatile bool s_busy;

static void heartbeat_cb(void *arg)
{
    (void)arg;
    s_tick = (s_tick + 1) % AKN_LED_TICKS;
    bool on = s_busy || s_tick < AKN_LED_ON_TICKS;
    (void)gpio_set_level(akn_board_pins()->led_status, on ? 1 : 0);
}

void akn_board_led_busy(bool on)
{
    s_busy = on;
    (void)gpio_set_level(akn_board_pins()->led_status, on ? 1 : 0);
}

akn_err_t akn_board_heartbeat_start(void)
{
    if (s_timer != NULL) {
        return AKN_ERR_STATE;
    }

    const esp_timer_create_args_t args = {
        .callback = heartbeat_cb,
        .dispatch_method = ESP_TIMER_TASK,
        .name = "akn_led",
    };
    if (esp_timer_create(&args, &s_timer) != ESP_OK) {
        s_timer = NULL;
        return AKN_ERR_IO;
    }

    /* First blink immediately, not one tick after start. */
    s_tick = 0;
    (void)gpio_set_level(akn_board_pins()->led_status, 1);

    if (esp_timer_start_periodic(s_timer, AKN_LED_TICK_US) != ESP_OK) {
        (void)esp_timer_delete(s_timer);
        s_timer = NULL;
        (void)gpio_set_level(akn_board_pins()->led_status, 0);
        return AKN_ERR_IO;
    }

    return AKN_OK;
}
