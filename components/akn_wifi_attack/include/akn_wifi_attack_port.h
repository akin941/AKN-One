/*
 * akn_wifi_attack_port.h — radio-side API for akn_wifi_attack (AKN-0001).
 * Target-only: declares the esp_wifi-backed transmit and monitor-mode control
 * that port/wifi_attack_port.c implements. The pure byte builder (dot11_mgmt_build)
 * lives in akn_wifi_attack.h; this header exposes how to use a built frame on
 * the radio. Not host-tested — it only ever runs where esp_wifi exists.
 */
#pragma once

#include <stddef.h>
#include "akn_err.h"

/* Send one built management frame on the station interface. len is a byte count:
 * esp_wifi_80211_tx transmits exactly these bytes, no length field. */
akn_err_t akn_wifi_attack_tx(const uint8_t *frame, size_t len);

/* Enter (enable != 0) or leave monitor / promiscuous receive mode on a bare
 * radio: no station, no AP. */
akn_err_t akn_wifi_attack_monitor(int enable);

/* Leave monitor mode and bring the radio down; safe whether or not open. */
void akn_wifi_attack_monitor_exit(void);
