/*
 * akn_settings.h — L3 typed settings over NVS (TASKS.md AKN-0204).
 *
 * Four small settings, each a u8 with a range, a step and a default, kept
 * in RAM and persisted in the NVS namespace "akn" on commit. A change is
 * published as AKN_EVT_SYSTEM / AKN_SYS_SETTING (system.arg = the
 * akn_setting_t); the composition root applies it to the service that
 * owns it (L3 services may not call each other).
 */
#pragma once

#include <stdint.h>
#include "akn_err.h"

/* AKN_EVT_SYSTEM system.id (ARCHITECTURE §6.3 keeps the id table). */
#define AKN_SYS_SETTING 3u

typedef enum {
    AKN_SET_BRIGHTNESS, /* backlight %, 10..100 step 10, default 100 */
    AKN_SET_VOLUME,     /* 0 Off, 1 Low, 2 Medium, 3 High (default) */
    AKN_SET_REPEAT,     /* key repeat: 0 Slow, 1 Normal (default), 2 Fast */
    AKN_SET_LOG_LEVEL,  /* 0 Error, 1 Warn, 2 Info (default), 3 Debug */
    AKN_SET_SCREEN_OFF, /* 0 Off, 1 = 1 min, 2 = 2 min (default), 3 = 5 min, 4 = 10 min (ADR-0038)
                           */
    AKN_SET_COUNT
} akn_setting_t;

typedef struct {
    const char *name; /* "brightness" — logs and the Settings app */
    const char *key;  /* NVS key, <= 15 chars */
    uint8_t min, max, step, def;
    const char *const *labels; /* one per value for enumerations; NULL for numbers */
} akn_setting_desc_t;

/*
 * Opens NVS and loads every setting, falling back to defaults key by key;
 * never fails the boot. A full or outdated NVS partition is erased and
 * re-created (IDF's documented recovery: NVS holds only settings); an
 * unusable store leaves the settings in RAM only. Logs exactly one line:
 *     settings: loaded brightness=<v> volume=<v> repeat=<v> loglvl=<v> (<nvs|defaults|ram>)
 * AKN_ERR_STATE if already initialised.
 */
akn_err_t akn_settings_init(void);

/* Any task. Before init: the default. */
uint8_t akn_settings_get(akn_setting_t key);

/* UI task. Validates (AKN_ERR_INVALID_ARG out of range or off-step),
 * stores in RAM and, if the value changed, publishes AKN_SYS_SETTING and
 * logs `settings: <name>=<value>`. Nothing is written until commit. */
akn_err_t akn_settings_set(akn_setting_t key, uint8_t value);

/* Writes the changed settings to NVS: `settings: committed n=<k>` (nothing
 * changed: no write, no log). AKN_ERR_IO when the store is unavailable. */
akn_err_t akn_settings_commit(void);

/* Every setting back to its default (published as changes), then commit. */
akn_err_t akn_settings_restore_defaults(void);

/* Where the loaded values came from (AKN-0707, the self-test): the store, defaults because the
 * store was new, or RAM only because it could not be opened. RAM before init. */
typedef enum {
    AKN_SETTINGS_FROM_NVS,
    AKN_SETTINGS_FROM_DEFAULTS,
    AKN_SETTINGS_FROM_RAM,
} akn_settings_source_t;

akn_settings_source_t akn_settings_source(void);

/* NULL for an invalid key. */
const akn_setting_desc_t *akn_settings_desc(akn_setting_t key);
