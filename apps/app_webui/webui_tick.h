/*
 * webui_tick.h — periodic AKN_EVT_TICK source for the Web UI app
 * (TASKS.md AKN-0037, ADR-0085). Target-only: webui_tick.c uses an esp_timer
 * task callback; host UI tests provide their own stubs and drive AKN_EVT_TICK
 * manually. The timer touches no radio or socket; it only wakes the UI to
 * refresh the clients/last-request status from akn_webui_stats().
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 500 ms tick source. Idempotent while running; stop is
 * safe when not running and deletes the timer. */
akn_err_t webui_tick_start(void);
void webui_tick_stop(void);
