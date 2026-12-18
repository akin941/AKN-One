/*
 * wps_tick.h — periodic AKN_EVT_TICK source for the WiFi: WPS PIN app
 * (TASKS.md AKN-0034). Target-only: wps_tick.c uses an esp_timer callback
 * while a run is active; host UI tests provide their own stub and publish
 * AKN_EVT_TICK, so the app logic stays host-testable.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 20 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t wps_tick_start(void);
void wps_tick_stop(void);
