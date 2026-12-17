/*
 * ui_port_settings.c — host UI test port: akn_settings.h over the real
 * settings_core.c and the fake NVS (test/host/support/fake_nvs.c), so the
 * real Settings app runs on the host (TASKS.md AKN-0205). Changes are
 * published on the bus as the NVS port does; logging matches its lines.
 */
#include "fake_nvs.h"
#include "settings_core.h"
#include "akn_event.h"
#include "akn_log.h"
#include "akn_settings.h"

static settings_core_t s_core;
static bool s_ready;

static void changed(akn_setting_t key, uint8_t value, void *ctx)
{
    (void)ctx;
    AKN_LOGI("settings", "%s=%u", settings_desc(key)->name, (unsigned)value);
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_SETTING;
    e.system.arg = (int32_t)key;
    (void)akn_event_publish(&e);
}

static const settings_hooks_t k_hooks = {changed, NULL, NULL};

akn_err_t akn_settings_init(void)
{
    settings_core_load(&s_core, &fake_nvs, &k_hooks);
    s_ready = true;
    return AKN_OK;
}

uint8_t akn_settings_get(akn_setting_t key)
{
    return s_ready ? s_core.value[key] : settings_desc(key)->def;
}

akn_err_t akn_settings_set(akn_setting_t key, uint8_t value)
{
    return settings_core_set(&s_core, key, value, &k_hooks);
}

akn_err_t akn_settings_commit(void)
{
    uint32_t n = 0;
    akn_err_t err = settings_core_commit(&s_core, &n);
    if (err == AKN_OK && n > 0) {
        AKN_LOGI("settings", "committed n=%u", (unsigned)n);
    }
    return err;
}

akn_err_t akn_settings_restore_defaults(void)
{
    settings_core_restore(&s_core, &k_hooks);
    return akn_settings_commit();
}

const akn_setting_desc_t *akn_settings_desc(akn_setting_t key)
{
    return settings_desc(key);
}
