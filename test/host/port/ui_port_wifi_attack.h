/*
 * ui_port_wifi_attack.h — host UI test port: fake akn_wifi_attack port and
 * tick source for the real deauth/disassoc app (TASKS.md AKN-0006). Records
 * radio opens/closes, channel, transmitted frames and the tick source state,
 * and can inject an open or TX failure.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

void ui_port_wifi_attack_reset(void);
void ui_port_wifi_attack_fail_open(akn_err_t err);
void ui_port_wifi_attack_fail_tx(akn_err_t err);
unsigned ui_port_wifi_attack_opens(void);
unsigned ui_port_wifi_attack_closes(void);
uint8_t ui_port_wifi_attack_channel(void);
bool ui_port_wifi_attack_is_open(void);
bool ui_port_wifi_attack_monitor_on(void);
bool ui_port_wifi_attack_tick_running(void);
unsigned ui_port_wifi_attack_tx_count(void);
size_t ui_port_wifi_attack_last_len(void);
const uint8_t *ui_port_wifi_attack_last_frame(void);

/* Inject one received frame into the fake monitor RX queue (AKN-0009). */
void ui_port_wifi_attack_rx_clear(void);
void ui_port_wifi_attack_rx_push(const uint8_t *frame, size_t len, int8_t rssi, uint8_t channel,
                                 uint64_t timestamp_us);
