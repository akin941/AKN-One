/*
 * akn_power.c — the power service, part 1 (TASKS.md AKN-1302, ADR-0038). See akn_power.h.
 */
#include "akn_power.h"

#include "akn_display.h"
#include "akn_hal.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_settings.h"

static const uint8_t k_minutes[] = {0u, 1u, 2u, 5u, 10u}; /* AKN_SET_SCREEN_OFF's values */

static power_idle_t s_idle;
static bool s_ready;
static power_state_t s_shown;

static uint32_t now_ms(void)
{
    return (uint32_t)(akn_hal_now_us() / 1000u);
}

static uint32_t timeout_min(void)
{
    uint8_t v = akn_settings_get(AKN_SET_SCREEN_OFF);
    return v < sizeof k_minutes ? k_minutes[v] : 0u;
}

static void show(void)
{
    s_shown = s_idle.state;
    (void)akn_display_set_backlight(
        power_idle_level(&s_idle, akn_settings_get(AKN_SET_BRIGHTNESS)));
}

static void log_timeout(void)
{
    uint32_t m = timeout_min();
    if (m == 0u) {
        AKN_LOGI("power", "screen off after never");
    } else {
        AKN_LOGI("power", "screen off after %lu min", (unsigned long)m);
    }
}

akn_err_t akn_power_init(void)
{
    if (s_ready) {
        return AKN_ERR_STATE;
    }
    power_idle_init(&s_idle, timeout_min(), now_ms());
    s_ready = true;
    show();
    log_timeout();
    return AKN_OK;
}

static power_key_action_t action_of(uint8_t a)
{
    switch (a) {
        case AKN_KEY_PRESS:
            return POWER_KEY_PRESS;
        case AKN_KEY_RELEASE:
            return POWER_KEY_RELEASE;
        case AKN_KEY_REPEAT:
            return POWER_KEY_REPEAT;
        case AKN_KEY_LONG:
            return POWER_KEY_LONG;
        case AKN_KEY_SHORT:
            return POWER_KEY_SHORT;
        default:
            return POWER_KEY_OTHER;
    }
}

bool akn_power_key_filter(const akn_event_t *e)
{
    if (!s_ready || e->type != AKN_EVT_KEY) {
        return false;
    }
    power_state_t before = s_idle.state;
    bool swallowing = (s_idle.swallow != POWER_NO_KEY);
    bool consume = power_idle_filter(&s_idle, e->key.key, action_of(e->key.action), now_ms());
    if (!swallowing && before != POWER_ACTIVE) {
        AKN_LOGI("power", "%s", consume ? "wake (key consumed)" : "wake");
        show();
    }
    return consume;
}

void akn_power_frame(void)
{
    if (!s_ready) {
        return;
    }
    power_state_t st = power_idle_tick(&s_idle, now_ms());
    if (st != s_shown) {
        if (st != POWER_ACTIVE) {
            AKN_LOGI("power", "%s", power_state_str(st));
        }
        show();
    }
}

void akn_power_settings_changed(void)
{
    if (!s_ready) {
        return;
    }
    uint32_t before = s_idle.timeout_ms;
    power_idle_set_timeout(&s_idle, timeout_min(), now_ms());
    if (s_idle.timeout_ms != before) {
        log_timeout();
    }
    show();
}

void akn_power_hold(void)
{
    if (!s_ready) {
        return;
    }
    power_idle_hold(&s_idle, now_ms());
    AKN_LOGI("power", "hold n=%lu", (unsigned long)s_idle.holds);
    if (s_shown != POWER_ACTIVE) {
        show();
    }
}

void akn_power_release(void)
{
    if (!s_ready) {
        return;
    }
    power_idle_release(&s_idle, now_ms());
    AKN_LOGI("power", "release n=%lu", (unsigned long)s_idle.holds);
}

power_state_t akn_power_state(void)
{
    return s_idle.state;
}
