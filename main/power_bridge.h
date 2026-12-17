/*
 * power_bridge.h — app worker -> power service (TASKS.md AKN-1303, ADR-0038 §4). The composition
 * root's wiring, so akn_app never calls akn_power: while an app's worker runs, the screen is
 * held on.
 */
#pragma once

#include "akn_err.h"

/* Subscribes to AKN_SYS_APP_WORKER. Call after akn_power_init(). */
akn_err_t power_bridge_init(void);
