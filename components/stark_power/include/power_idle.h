/*
 * power_idle.h — the backlight's idle policy (TASKS.md STARK-1301, ADR-0038 §1-4). Pure: the clock
 * is passed in, so the same machine runs on the target and in host tests.
 *
 *   ACTIVE --idle half the timeout--> DIM --idle the whole timeout--> OFF
 *   any key: back to ACTIVE (consumed only from OFF: a dark screen never acts on a key)
 *   a hold: back to ACTIVE and nothing dims until the last release, which restarts the idle time
 *
 * A timeout of 0 is "Off": the screen never dims.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define POWER_DIM_PCT 20u /* the dimmed backlight, or the brightness if lower */

typedef enum {
    POWER_ACTIVE = 0,
    POWER_DIM,
    POWER_OFF,
} power_state_t;

/* A key event's kind, as the input service reports it (stark_input.h), for power_idle_filter. */
typedef enum {
    POWER_KEY_PRESS = 0,
    POWER_KEY_RELEASE,
    POWER_KEY_REPEAT,
    POWER_KEY_LONG,
    POWER_KEY_SHORT,
    POWER_KEY_OTHER, /* a chord */
} power_key_action_t;

#define POWER_NO_KEY 0xFFu

typedef struct {
    power_state_t state;
    uint32_t last_ms;    /* the last key, hold release or setting change */
    uint32_t timeout_ms; /* 0: never */
    uint32_t holds;
    uint8_t swallow;   /* the key whose events are consumed (POWER_NO_KEY: none) */
    bool swallow_long; /* that press has reached LONG: no SHORT will follow its release */
} power_idle_t;

void power_idle_init(power_idle_t *p, uint32_t timeout_min, uint32_t now_ms);

/* A key event at now_ms. Returns true when the key must be consumed (the screen was OFF). */
bool power_idle_key(power_idle_t *p, uint32_t now_ms);

/* Every key event, in order (the UI's key filter). Returns true when it must be consumed: the
 * first event of a key on a dark screen, and every later event of that same press. A press ends
 * with RELEASE then SHORT, or with LONG ... RELEASE (stark_input.h); the swallow ends there, so
 * neither the SHORT that follows a release nor a LONG ever reaches the UI. Other keys are
 * unaffected (they wake the screen as power_idle_key does). */
bool power_idle_filter(power_idle_t *p, uint8_t key, power_key_action_t action, uint32_t now_ms);

/* Advances the state by the time. Returns the state after it. */
power_state_t power_idle_tick(power_idle_t *p, uint32_t now_ms);

void power_idle_hold(power_idle_t *p, uint32_t now_ms);
void power_idle_release(power_idle_t *p, uint32_t now_ms);

/* A new "Screen off" value in minutes (0: never); the idle time restarts and the screen wakes. */
void power_idle_set_timeout(power_idle_t *p, uint32_t timeout_min, uint32_t now_ms);

/* The backlight percentage for the current state, given the brightness setting. */
uint8_t power_idle_level(const power_idle_t *p, uint8_t brightness);

const char *power_state_str(power_state_t st);
