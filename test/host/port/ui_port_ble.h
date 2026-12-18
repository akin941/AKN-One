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
#include "akn_ble_gatt.h"
#include "akn_ble_gatt_port.h"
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

/* Fake GATT client port (TASKS.md AKN-0012): canned connection progress,
 * model and read completion so the app's GATT flow runs without NimBLE. */
void ui_port_ble_gatt_reset(void);
void ui_port_ble_gatt_set_model(const akn_gatt_model_t *m);
void ui_port_ble_gatt_fail_connect(akn_err_t err);
void ui_port_ble_gatt_fail_read(akn_err_t err);
void ui_port_ble_gatt_step_discovering(void);
void ui_port_ble_gatt_step_ready(void);
void ui_port_ble_gatt_step_disconnect(akn_gatt_port_reason_t reason);
void ui_port_ble_gatt_step_read(bool ok, uint16_t handle, const uint8_t *data, size_t len);
unsigned ui_port_ble_gatt_connects(void);
unsigned ui_port_ble_gatt_cancels(void);
unsigned ui_port_ble_gatt_reads(void);
uint16_t ui_port_ble_gatt_last_read_handle(void);
uint8_t ui_port_ble_gatt_last_addr_type(void);
const uint8_t *ui_port_ble_gatt_last_addr(void);
akn_gatt_port_state_t ui_port_ble_gatt_state(void);

/* Fake connection-flood attempt seam (AKN-0024): no automatic completion;
 * tests call ui_port_ble_conn_step_result() to deliver the result. */
void ui_port_ble_conn_step_result(akn_gatt_conn_result_t result);
unsigned ui_port_ble_conn_attempts(void);
unsigned ui_port_ble_conn_cancels(void);
bool ui_port_ble_conn_active(void);
const uint8_t *ui_port_ble_conn_last_addr(void);
uint8_t ui_port_ble_conn_last_addr_type(void);
uint32_t ui_port_ble_conn_last_timeout_ms(void);
