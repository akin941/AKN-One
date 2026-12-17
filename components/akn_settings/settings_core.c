/*
 * settings_core.c — the settings table and logic (settings_core.h). Pure.
 */
#include "settings_core.h"
#include <stddef.h>

static const char *const k_volume[] = {"Off", "Low", "Medium", "High"};
static const char *const k_repeat[] = {"Slow", "Normal", "Fast"};
static const char *const k_loglvl[] = {"Error", "Warn", "Info", "Debug"};
static const char *const k_scroff[] = {"Off", "1 min", "2 min", "5 min", "10 min"};

/* The only place a setting is defined (TASKS.md AKN-0204). */
static const akn_setting_desc_t k_desc[AKN_SET_COUNT] = {
    [AKN_SET_BRIGHTNESS] = {"brightness", "bright", 10, 100, 10, 100, NULL},
    [AKN_SET_VOLUME] = {"volume", "volume", 0, 3, 1, 3, k_volume},
    [AKN_SET_REPEAT] = {"repeat", "repeat", 0, 2, 1, 1, k_repeat},
    [AKN_SET_LOG_LEVEL] = {"loglvl", "loglvl", 0, 3, 1, 2, k_loglvl},
    [AKN_SET_SCREEN_OFF] = {"scroff", "scroff", 0, 4, 1, 2, k_scroff},
};

const akn_setting_desc_t *settings_desc(akn_setting_t key)
{
    return (unsigned)key < AKN_SET_COUNT ? &k_desc[key] : NULL;
}

bool settings_valid(akn_setting_t key, uint8_t value)
{
    const akn_setting_desc_t *d = settings_desc(key);
    return d != NULL && value >= d->min && value <= d->max && (value - d->min) % d->step == 0;
}

static void notify(const settings_hooks_t *h, akn_setting_t key, uint8_t value)
{
    if (h != NULL && h->changed != NULL) {
        h->changed(key, value, h->ctx);
    }
}

void settings_core_load(settings_core_t *c, const settings_store_t *store,
                        const settings_hooks_t *hooks)
{
    for (int k = 0; k < AKN_SET_COUNT; k++) {
        c->value[k] = k_desc[k].def;
        c->dirty[k] = false;
    }
    c->store = store;
    c->schema_dirty = false;
    c->source = SETTINGS_FROM_RAM;
    if (store == NULL) {
        return;
    }
    uint8_t schema = 0;
    akn_err_t err = store->get_u8(store->ctx, "schema", &schema);
    if (err == AKN_ERR_NOT_FOUND) {
        c->source = SETTINGS_FROM_DEFAULTS; /* a new store */
        c->schema_dirty = true;
        uint32_t n = 0;
        (void)settings_core_commit(c, &n); /* a failure here is retried at the next commit */
        return;
    }
    if (err != AKN_OK) {
        c->store = NULL; /* unreadable: RAM only */
        return;
    }
    c->source = SETTINGS_FROM_NVS;
    for (int k = 0; k < AKN_SET_COUNT; k++) {
        uint8_t v = 0;
        err = store->get_u8(store->ctx, k_desc[k].key, &v);
        if (err == AKN_OK && settings_valid((akn_setting_t)k, v)) {
            c->value[k] = v;
        } else if (err != AKN_ERR_NOT_FOUND) { /* out of range, or unreadable */
            if (hooks != NULL && hooks->invalid != NULL) {
                hooks->invalid((akn_setting_t)k, v, hooks->ctx);
            }
            c->dirty[k] = true; /* rewritten with the default at the next commit */
        }
    }
}

akn_err_t settings_core_set(settings_core_t *c, akn_setting_t key, uint8_t value,
                              const settings_hooks_t *hooks)
{
    if (!settings_valid(key, value)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->value[key] != value) {
        c->value[key] = value;
        c->dirty[key] = true;
        notify(hooks, key, value);
    }
    return AKN_OK;
}

akn_err_t settings_core_commit(settings_core_t *c, uint32_t *written)
{
    *written = 0;
    if (c->store == NULL) {
        return AKN_ERR_IO;
    }
    const settings_store_t *s = c->store;
    uint32_t n = 0;
    if (c->schema_dirty) {
        AKN_CHECK_RET(s->set_u8(s->ctx, "schema", (uint8_t)SETTINGS_SCHEMA));
    }
    for (int k = 0; k < AKN_SET_COUNT; k++) {
        if (c->dirty[k]) {
            AKN_CHECK_RET(s->set_u8(s->ctx, k_desc[k].key, c->value[k]));
            n++;
        }
    }
    if (n == 0 && !c->schema_dirty) {
        return AKN_OK; /* nothing to write */
    }
    AKN_CHECK_RET(s->commit(s->ctx));
    c->schema_dirty = false;
    for (int k = 0; k < AKN_SET_COUNT; k++) {
        c->dirty[k] = false;
    }
    *written = n;
    return AKN_OK;
}

void settings_core_restore(settings_core_t *c, const settings_hooks_t *hooks)
{
    for (int k = 0; k < AKN_SET_COUNT; k++) {
        (void)settings_core_set(c, (akn_setting_t)k, k_desc[k].def, hooks);
    }
}
