/*
 * ui_port_wifi.h — host UI test port: a fake akn_wifi / akn_ble service pair
 * for the real Wi-Fi/BLE app (TASKS.md AKN-0005): the test sets the survey
 * (APs, security audits), the capture summaries and the channel/RSSI history
 * the app snapshots, and checks start/stop pairing.
 */
#pragma once

#include <stdbool.h>
#include "akn_wifi.h"
#include "akn_ble.h"

void ui_port_wifi_reset(void);
void ui_port_wifi_set_up(bool up);
void ui_port_wifi_set_survey(const wifi_survey_t *s);
void ui_port_wifi_set_capture(const wifi_capture_t *c);
void ui_port_wifi_set_history(const wifi_history_t *h);
int ui_port_wifi_starts(void);
int ui_port_wifi_stops(void);
uint8_t ui_port_wifi_pinned_channel(void);
void ui_port_wifi_ring_clear(void);
akn_err_t ui_port_wifi_ring_push(const uint8_t *frame, size_t len, int8_t rssi, uint8_t channel,
                                 uint64_t timestamp_us);

void ui_port_ble_reset(void);
void ui_port_ble_set_up(bool up);
void ui_port_ble_set_devices(const ble_svc_t *s);
int ui_port_ble_starts(void);
int ui_port_ble_stops(void);
