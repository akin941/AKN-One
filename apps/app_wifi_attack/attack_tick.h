/*
 * attack_tick.h — periodic AKN_EVT_TICK source for the Wi-Fi deauth app
 * (TASKS.md AKN-0006, ADR-0057). Target-only: attack_tick.c uses an
 * esp_timer task callback. Host UI tests provide their own stubs and drive
 * AKN_EVT_TICK manually, so the app logic stays host-testable.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 20 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t attack_tick_start(void);
void attack_tick_stop(void);
