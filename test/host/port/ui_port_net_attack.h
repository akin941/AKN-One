/*
 * ui_port_net_attack.h — host UI test port: fake akn_net_attack port and
 * arp_tick source for the real Net: ARP Spoof app (TASKS.md AKN-0022).
 * Records opens/closes, channel, monitor state, transmitted frames and the
 * tick source; injects RX frames and one-shot open/TX failures. No radio.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

void ui_port_net_attack_reset(void);
void ui_port_net_attack_fail_open(akn_err_t err);
void ui_port_net_attack_fail_tx(akn_err_t err); /* every TX fails until cleared (AKN_OK) */
unsigned ui_port_net_attack_opens(void);
unsigned ui_port_net_attack_closes(void);
uint8_t ui_port_net_attack_channel(void);
bool ui_port_net_attack_is_open(void);
bool ui_port_net_attack_monitor_on(void);
bool ui_port_net_attack_tick_running(void);
unsigned ui_port_net_attack_tx_count(void);
unsigned ui_port_net_attack_tx_errors(void);
unsigned ui_port_net_attack_frames(void);
size_t ui_port_net_attack_frame(unsigned idx, const uint8_t **frame);
size_t ui_port_net_attack_last_len(void);
const uint8_t *ui_port_net_attack_last_frame(void);
void ui_port_net_attack_clear_frames(void);

void ui_port_net_attack_rx_clear(void);
void ui_port_net_attack_rx_push(const uint8_t *frame, size_t len);
