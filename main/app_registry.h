/*
 * app_registry.h — the firmware's apps, one extern per app (ADR-0009,
 * ADR-0016). Adding an app: a new apps/app_<name>/ directory, one line here
 * and one line in akn_apps[] in app_registry.c — nothing under
 * components/ (ARCHITECTURE §11, apps/README.md).
 */
#pragma once

#include <stddef.h>
#include "akn_app.h"

extern const akn_app_t app_about;
extern const akn_app_t app_diagnostics;
extern const akn_app_t app_selftest;
extern const akn_app_t app_buzzertest;
extern const akn_app_t app_displaytest;
extern const akn_app_t app_inputtest;
extern const akn_app_t app_hello;
extern const akn_app_t app_apptest;
extern const akn_app_t app_gpio;
extern const akn_app_t app_i2c;
extern const akn_app_t app_spi;
extern const akn_app_t app_uart;
extern const akn_app_t app_nfc;
extern const akn_app_t app_ir;
extern const akn_app_t app_subghz;
extern const akn_app_t app_wifi;
extern const akn_app_t app_wifi_attack;
extern const akn_app_t app_wifi_beacon;
extern const akn_app_t app_wifi_evil_twin;
extern const akn_app_t app_wifi_pmkid;
extern const akn_app_t app_wps;
extern const akn_app_t app_ble;
extern const akn_app_t app_lf;
extern const akn_app_t app_hid;
extern const akn_app_t app_fwupdate;
extern const akn_app_t app_modules;
extern const akn_app_t app_storage;
extern const akn_app_t app_settings;
extern const akn_app_t app_net_toolkit;
extern const akn_app_t app_net_attack;
extern const akn_app_t app_net_dnsdhcp;
extern const akn_app_t app_webui;
extern const akn_app_t app_node;
extern const akn_app_t app_crypto;

/* The registry, in registry order, and its length (for akn_app_init()). */
extern const akn_app_t *const akn_apps[];
extern const size_t akn_apps_count;
