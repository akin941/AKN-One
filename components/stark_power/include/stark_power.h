/*
 * stark_power.h — the power service, part 1 (TASKS.md STARK-1302, ADR-0038). It binds the pure idle
 * policy (power_idle.h) to the clock and the backlight. The composition root installs
 * stark_power_key_filter and stark_power_frame as stark_ui's hooks, so the UI depends on no
 * service: the first key on a dark screen, and every later event of that key until its release,
 * is consumed. The backlight level is the service's: a brightness change goes through
 * stark_power_settings_changed(). UI task only.
 *
 * Log lines: `power: screen off after <n> min` (or `never`), `power: dim`, `power: off`,
 * `power: wake`, `power: wake (key consumed)`, `power: hold n=<k>`, `power: release n=<k>`.
 */
#pragma once

#include <stdbool.h>

#include "power_idle.h"
#include "stark_err.h"
#include "stark_event.h"

/* Reads the brightness and "Screen off" settings and sets the backlight. STARK_ERR_STATE if
 * already initialised. */
stark_err_t stark_power_init(void);

/* stark_ui's key filter: true consumes the event. */
bool stark_power_key_filter(const stark_event_t *e);

/* stark_ui's frame hook: advances the policy and sets the backlight when the state changes. */
void stark_power_frame(void);

/* The brightness or "Screen off" setting changed: re-reads both and applies them. */
void stark_power_settings_changed(void);

/* Visible work in progress (ADR-0038 §4): counted; the screen stays on until the last release. */
void stark_power_hold(void);
void stark_power_release(void);

power_state_t stark_power_state(void);
