/*
 * portal_tick.h — periodic AKN_EVT_TICK source for the Wi-Fi Evil Twin app
 * (TASKS.md AKN-0008, ADR-0059). Target-only: portal_tick.c uses an esp_timer
 * task callback. Host UI tests provide their own stubs and drive AKN_EVT_TICK
 * manually, so the app logic stays host-testable.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 500 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t portal_tick_start(void);
void portal_tick_stop(void);
