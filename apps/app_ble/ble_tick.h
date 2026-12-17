/*
 * ble_tick.h — periodic AKN_EVT_TICK source for the BLE spam app
 * (TASKS.md AKN-0011, ADR-0061). Target-only: esp_timer task callback.
 * Host UI tests provide their own stubs and drive AKN_EVT_TICK manually.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 20 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t ble_tick_start(void);
void ble_tick_stop(void);
