/*
 * capture_tick.h — periodic AKN_EVT_TICK source for the Wi-Fi PMKID /
 * handshake capture app (TASKS.md AKN-0009, ADR-0060). Target-only: uses an
 * esp_timer task callback; host UI tests provide their own stubs and drive
 * AKN_EVT_TICK manually.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 20 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t capture_tick_start(void);
void capture_tick_stop(void);
