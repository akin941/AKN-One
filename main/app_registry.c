/*
 * app_registry.c — the one explicit, static app registry (ADR-0009), at the
 * composition root (ADR-0016). No linker sections, no section walking: an
 * app is listed here or it does not exist.
 */
#include "app_registry.h"

/* One line per app — see app_registry.h. Kept out of clang-format so that
 * adding an app stays a one-line change. */
/* clang-format off */
const akn_app_t *const akn_apps[] = {
    &app_about,
    &app_diagnostics,
    &app_selftest,
    &app_inputtest,
    &app_displaytest,
    &app_buzzertest,
    &app_apptest,
    &app_hello,
    &app_hid,
    &app_fwupdate,
    &app_gpio,
    &app_i2c,
    &app_spi,
    &app_uart,
    &app_nfc,
    &app_ir,
    &app_subghz,
    &app_wifi,
    &app_wifi_attack,
    &app_wifi_beacon,
    &app_wifi_evil_twin,
    &app_wifi_pmkid,
    &app_wps,
    &app_ble,
    &app_lf,
    &app_modules,
    &app_storage,
    &app_settings,
    &app_net_toolkit,
    &app_net_attack,
    &app_net_dnsdhcp,
    &app_webui,
    &app_node,
    &app_crypto,
};
/* clang-format on */

const size_t akn_apps_count = sizeof akn_apps / sizeof akn_apps[0];
