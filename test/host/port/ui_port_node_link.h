/*
 * ui_port_node_link.h — host UI test port: fake akn_node_link port and
 * node_tick source for the real Node: Link app (TASKS.md AKN-0030). Records
 * opens/closes/TX frames, injects canned node replies (PONG, STATUS, two
 * SCAN_RESULT chunks, DEAUTH_DONE, BEACON_START/STOP ACK, two BLE_SCAN_RESULT
 * chunks and BLE_ADV_START/STOP ACK/ERROR) from one node and can go silent
 * for timeout tests. No radio.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"

void ui_port_node_link_reset(void);
void ui_port_node_link_fail_open(akn_err_t err);
void ui_port_node_link_fail_send(akn_err_t err);
void ui_port_node_link_set_silent(bool silent);
void ui_port_node_link_ble_busy(bool busy);
void ui_port_node_link_ble_not_running(bool yes);
void ui_port_node_link_pmkid_busy(bool busy);
void ui_port_node_link_pmkid_not_running(bool yes);
/* Push PMKID_DONE(COMPLETED) right after the START result chunks. */
void ui_port_node_link_pmkid_complete_on_start(bool yes);
/* Optional C3 NFC/IR fakes (AKN-0036): BUSY on NFC/IR commands, NFC no tag,
 * IR capture with no signal. */
void ui_port_node_link_ext_busy(bool busy);
void ui_port_node_link_nfc_no_tag(bool no_tag);
void ui_port_node_link_ir_capture_empty(bool empty);

unsigned ui_port_node_link_opens(void);
unsigned ui_port_node_link_closes(void);
bool ui_port_node_link_is_open(void);
uint8_t ui_port_node_link_channel(void);
bool ui_port_node_link_tick_running(void);
unsigned ui_port_node_link_tx_count(void);
const uint8_t *ui_port_node_link_last_frame(void);
size_t ui_port_node_link_last_len(void);
