/*
 * dnsdhcp_tick.h — periodic AKN_EVT_TICK source for the Net: DNS/DHCP app
 * (TASKS.md AKN-0023). Target-only: dnsdhcp_tick.c uses an esp_timer task
 * callback. Host UI tests provide their own stubs and drive AKN_EVT_TICK
 * manually so the app logic stays host-testable.
 */
#pragma once

#include "akn_err.h"

/* Start / stop the 100 ms tick source. start is idempotent while running;
 * stop is safe when not running and deletes the timer. */
akn_err_t dnsdhcp_tick_start(void);
void dnsdhcp_tick_stop(void);
