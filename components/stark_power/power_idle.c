/*
 * power_idle.c — the backlight's idle policy (TASKS.md STARK-1301, ADR-0038). See power_idle.h.
 */
#include "power_idle.h"

#include <stddef.h>

#define MS_PER_MIN 60000u

void power_idle_init(power_idle_t *p, uint32_t timeout_min, uint32_t now_ms)
{
    p->state = POWER_ACTIVE;
    p->last_ms = now_ms;
    p->timeout_ms = timeout_min * MS_PER_MIN;
    p->holds = 0u;
    p->swallow = POWER_NO_KEY;
    p->swallow_long = false;
}

bool power_idle_key(power_idle_t *p, uint32_t now_ms)
{
    bool consume = (p->state == POWER_OFF);
    p->state = POWER_ACTIVE;
    p->last_ms = now_ms;
    return consume;
}

bool power_idle_filter(power_idle_t *p, uint8_t key, power_key_action_t action, uint32_t now_ms)
{
    if (p->swallow != POWER_NO_KEY && key == p->swallow) {
        if (action == POWER_KEY_LONG) {
            p->swallow_long = true;
        }
        bool last = (action == POWER_KEY_SHORT) || (action == POWER_KEY_RELEASE && p->swallow_long);
        if (last) {
            p->swallow = POWER_NO_KEY;
            p->swallow_long = false;
        }
        p->last_ms = now_ms;
        return true;
    }
    if (!power_idle_key(p, now_ms)) {
        return false;
    }
    /* The screen was dark: this press only wakes it. Its later events are consumed until the
     * press ends; an event that already ends it (a SHORT, say) needs no swallow after it. */
    if (action != POWER_KEY_SHORT) {
        p->swallow = key;
        p->swallow_long = (action == POWER_KEY_LONG);
    }
    return true;
}

power_state_t power_idle_tick(power_idle_t *p, uint32_t now_ms)
{
    if (p->holds > 0u || p->timeout_ms == 0u) {
        p->state = POWER_ACTIVE;
        return p->state;
    }
    uint32_t idle = now_ms - p->last_ms; /* unsigned: correct across the clock's wrap */
    if (idle >= p->timeout_ms) {
        p->state = POWER_OFF;
    } else if (idle >= p->timeout_ms / 2u) {
        p->state = POWER_DIM;
    } else {
        p->state = POWER_ACTIVE;
    }
    return p->state;
}

void power_idle_hold(power_idle_t *p, uint32_t now_ms)
{
    (void)now_ms;
    p->holds++;
    p->state = POWER_ACTIVE;
}

void power_idle_release(power_idle_t *p, uint32_t now_ms)
{
    if (p->holds == 0u) {
        return;
    }
    p->holds--;
    if (p->holds == 0u) {
        p->last_ms = now_ms;
    }
}

void power_idle_set_timeout(power_idle_t *p, uint32_t timeout_min, uint32_t now_ms)
{
    p->timeout_ms = timeout_min * MS_PER_MIN;
    p->last_ms = now_ms;
    p->state = POWER_ACTIVE;
}

uint8_t power_idle_level(const power_idle_t *p, uint8_t brightness)
{
    switch (p->state) {
        case POWER_OFF:
            return 0u;
        case POWER_DIM:
            return brightness < POWER_DIM_PCT ? brightness : (uint8_t)POWER_DIM_PCT;
        case POWER_ACTIVE:
        default:
            return brightness;
    }
}

const char *power_state_str(power_state_t st)
{
    switch (st) {
        case POWER_ACTIVE:
            return "active";
        case POWER_DIM:
            return "dim";
        case POWER_OFF:
            return "off";
        default:
            return "?";
    }
}
