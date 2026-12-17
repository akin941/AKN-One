/*
 * ui_port_ble.h — host UI test port for the BLE Scanner/Spam app
 * (TASKS.md AKN-0011): fake akn_ble passive-scan service, fake NimBLE
 * advertising port and fake tick source. Records scan starts/stops, TX
 * start/stop and the last payload/effective parameters, and can inject a
 * start failure.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "ble_svc.h"

void ui_port_ble_reset(void);
void ui_port_ble_set_up(bool up);
void ui_port_ble_set_devices(const ble_svc_t *s);
int ui_port_ble_starts(void);
int ui_port_ble_stops(void);
bool ui_port_ble_running(void);

void ui_port_ble_attack_reset(void);
void ui_port_ble_attack_fail_start(akn_err_t err);
unsigned ui_port_ble_attack_starts(void);
unsigned ui_port_ble_attack_stops(void);
bool ui_port_ble_attack_active(void);
size_t ui_port_ble_adv_last_len(void);
const uint8_t *ui_port_ble_adv_last(void);
uint16_t ui_port_ble_adv_last_itvl_units(void);
uint32_t ui_port_ble_adv_last_duration_ms(void);
bool ui_port_ble_tick_running(void);
