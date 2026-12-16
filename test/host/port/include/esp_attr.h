/*
 * esp_attr.h — host UI test port shim (Tier 4B, docs/VALIDATION.md). NOT ESP-IDF: the one
 * placement attribute app sources use, so they build on the host. On the device
 * EXT_RAM_BSS_ATTR puts a zero-initialised static in PSRAM; on the host it means nothing.
 */
#pragma once

#define EXT_RAM_BSS_ATTR
