/*
 * settings_apply.c — settings -> services (settings_apply.h). Change events
 * arrive on the UI task (the bus's one consumer).
 */
#include "settings_apply.h"
#include "esp_log.h"
#include "sdkconfig.h"
#include "akn_buzzer.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_power.h"
#include "akn_settings.h"

/* Key repeat presets: Slow, Normal (the Kconfig timing), Fast. All inside
 * the Kconfig ranges (ARCHITECTURE §6.6). */
static const uint16_t k_repeat[3][2] = {
    {600, 180},
    {CONFIG_AKN_INPUT_REPEAT_DELAY_MS, CONFIG_AKN_INPUT_REPEAT_INTERVAL_MS},
    {250, 60},
};

static void apply_log_level(uint8_t v)
{
    static const esp_log_level_t k_level[4] = {ESP_LOG_ERROR, ESP_LOG_WARN, ESP_LOG_INFO,
                                               ESP_LOG_DEBUG};
    esp_log_level_t level = k_level[v];
    akn_log_set_level("*", (int)level);
    /* `key:` lines are DEBUG by contract (TESTING.md §4): kept at Info and
     * Debug, quietened with everything else at Warn and Error. */
    akn_log_set_level("key", (int)(level >= ESP_LOG_INFO ? ESP_LOG_DEBUG : level));
}

static void apply(akn_setting_t key)
{
    uint8_t v = akn_settings_get(key);
    akn_err_t err = AKN_OK;
    switch (key) {
        case AKN_SET_BRIGHTNESS:
            /* The power service owns the level while it runs (dimmed or off, ADR-0038); before
             * it starts, the panel takes the setting as it is. */
            err = akn_display_set_backlight(v);
            akn_power_settings_changed();
            break;
        case AKN_SET_VOLUME:
            err = akn_buzzer_set_volume(v);
            break;
        case AKN_SET_REPEAT:
            err = akn_input_set_timing(k_repeat[v][0], k_repeat[v][1]);
            break;
        case AKN_SET_LOG_LEVEL:
            apply_log_level(v);
            break;
        case AKN_SET_SCREEN_OFF:
            akn_power_settings_changed();
            break;
        case AKN_SET_COUNT:
            return;
    }
    if (err != AKN_OK) {
        AKN_LOGW("settings", "apply %s failed: %s", akn_settings_desc(key)->name,
                   akn_err_str(err));
        return;
    }
    AKN_LOGI("settings", "applied %s=%u", akn_settings_desc(key)->name, (unsigned)v);
}

static void on_setting(const akn_event_t *e, void *ctx)
{
    (void)ctx;
    if (e->system.id == AKN_SYS_SETTING && e->system.arg >= 0 &&
        e->system.arg < (int32_t)AKN_SET_COUNT) {
        apply((akn_setting_t)e->system.arg);
    }
}

akn_err_t settings_apply_init(void)
{
    for (int k = 0; k < AKN_SET_COUNT; k++) {
        apply((akn_setting_t)k);
    }
    return akn_event_subscribe(AKN_EVT_MASK(AKN_EVT_SYSTEM), on_setting, NULL);
}
