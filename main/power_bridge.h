/*
 * power_bridge.h — app worker -> power service (TASKS.md STARK-1303, ADR-0038 §4). The composition
 * root's wiring, so stark_app never calls stark_power: while an app's worker runs, the screen is
 * held on.
 */
#pragma once

#include "stark_err.h"

/* Subscribes to STARK_SYS_APP_WORKER. Call after stark_power_init(). */
stark_err_t power_bridge_init(void);
