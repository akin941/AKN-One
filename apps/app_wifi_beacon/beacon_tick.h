/*
 * beacon_tick.h — periodic AKN_EVT_TICK source for the Wi-Fi beacon/probe
 * flood app (TASKS.md AKN-0007, ADR-0058). Target-only: beacon_tick.c uses
 * an esp_timer task callback. Host UI tests provide their own stubs and
 * drive AKN_EVT_TICK manually, so the app logic stays host-testable.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 10 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t beacon_tick_start(void);
void beacon_tick_stop(void);
