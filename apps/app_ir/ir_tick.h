/*
 * ir_tick.h — periodic AKN_EVT_TICK source for the IR learn timeout
 * (TASKS.md AKN-0015). Target-only: uses an esp_timer task callback; host UI
 * tests provide no-op stubs in ui_port_ir.c and publish AKN_EVT_TICK by hand.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 200 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t irapp_tick_start(void);
void irapp_tick_stop(void);
