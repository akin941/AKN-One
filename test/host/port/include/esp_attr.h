/*
 * esp_attr.h — host UI test port shim (Tier 4B, docs/VALIDATION.md). NOT ESP-IDF: the one
 * placement attribute app sources use, so they build on the host. On the device
 * EXT_RAM_BSS_ATTR puts a zero-initialised static in PSRAM; on the host it means nothing.
 *
 * PSRAM dependency (AKN-0033, ADR-0080): ESP-IDF v6.1 defines EXT_RAM_BSS_ATTR as the
 * .ext_ram.bss section attribute only when CONFIG_SPIRAM_ALLOW_BSS_SEG_EXTERNAL_MEMORY=y
 * (set by the project's sdkconfig.defaults and inherited by production, kit and emulator
 * builds), and as an empty macro otherwise. A PSRAM-less build therefore still compiles
 * safely; its zero-initialised statics just stay in internal .bss, so the boot heap floor
 * is not guaranteed there. No board profile in this repository disables PSRAM.
 */
#pragma once

#define EXT_RAM_BSS_ATTR
