/*
 * stark_wifi_attack_port.h — radio-side API for stark_wifi_attack (AKN-0001).
 * Target-only: declares the esp_wifi-backed transmit and monitor-mode control
 * that port/wifi_attack_port.c implements. The pure byte builder (dot11_mgmt_build)
 * lives in stark_wifi_attack.h; this header exposes how to use a built frame on
 * the radio. Not host-tested — it only ever runs where esp_wifi exists.
 */
#pragma once

#include <stddef.h>
#include "stark_err.h"

/* Send one built management frame on the station interface. len is a byte count:
 * esp_wifi_80211_tx transmits exactly these bytes, no length field. */
stark_err_t stark_wifi_attack_tx(const uint8_t *frame, size_t len);

/* Enter (enable != 0) or leave monitor / promiscuous receive mode on a bare
 * radio: no station, no AP. */
stark_err_t stark_wifi_attack_monitor(int enable);

/* Leave monitor mode and bring the radio down; safe whether or not open. */
void stark_wifi_attack_monitor_exit(void);
