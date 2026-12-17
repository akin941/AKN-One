/*
 * nettool_tick.h — periodic AKN_EVT_TICK source for the Network Toolkit app
 * (TASKS.md AKN-0016). Target-only: nettool_tick.c uses an esp_timer task
 * callback; host UI tests provide their own no-op stub and publish ticks
 * manually.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 200 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t nettool_tick_start(void);
void nettool_tick_stop(void);
