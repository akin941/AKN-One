/*
 * app_registry.h — the firmware's apps, one extern per app (ADR-0009,
 * ADR-0016). Adding an app: a new apps/app_<name>/ directory, one line here
 * and one line in stark_apps[] in app_registry.c — nothing under
 * components/ (ARCHITECTURE §11, apps/README.md).
 */
#pragma once

#include <stddef.h>
#include "stark_app.h"

extern const stark_app_t app_about;
extern const stark_app_t app_diagnostics;
extern const stark_app_t app_selftest;
extern const stark_app_t app_buzzertest;
extern const stark_app_t app_displaytest;
extern const stark_app_t app_inputtest;
extern const stark_app_t app_hello;
extern const stark_app_t app_apptest;
extern const stark_app_t app_gpio;
extern const stark_app_t app_i2c;
extern const stark_app_t app_spi;
extern const stark_app_t app_uart;
extern const stark_app_t app_nfc;
extern const stark_app_t app_ir;
extern const stark_app_t app_subghz;
extern const stark_app_t app_wifi;
extern const stark_app_t app_lf;
extern const stark_app_t app_hid;
extern const stark_app_t app_fwupdate;
extern const stark_app_t app_modules;
extern const stark_app_t app_storage;
extern const stark_app_t app_settings;

/* The registry, in registry order, and its length (for stark_app_init()). */
extern const stark_app_t *const stark_apps[];
extern const size_t stark_apps_count;
