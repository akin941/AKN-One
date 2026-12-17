/*
 * ui_port_net_toolkit.h — host UI test port: a fake akn_net_toolkit port
 * (TASKS.md AKN-0016). Tests drive connect/ping/ARP/TCP/DNS outcomes and
 * inspect opens/closes/probe counts; the pure core source files are linked
 * alongside the real app.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_net_toolkit_port.h"

void ui_port_net_toolkit_reset(void);

/* ---- connect ------------------------------------------------------------ */
void ui_port_net_toolkit_fail_open(akn_err_t err);
void ui_port_net_toolkit_complete_connect(uint32_t ip, uint8_t prefix, uint32_t gateway);
void ui_port_net_toolkit_fail_connect(akn_net_error_t err);
void ui_port_net_toolkit_remote_disconnect(void);
int ui_port_net_toolkit_opens(void);
int ui_port_net_toolkit_closes(void);
bool ui_port_net_toolkit_is_open(void);
akn_net_state_t ui_port_net_toolkit_state(void);

/* ---- ping --------------------------------------------------------------- */
void ui_port_net_toolkit_set_live(const uint32_t *ips, const uint32_t *rtt_us, size_t n);
int ui_port_net_toolkit_pings(void);

/* ---- ARP ---------------------------------------------------------------- */
void ui_port_net_toolkit_set_arp(const akn_net_arp_entry_t *entries, size_t n);
void ui_port_net_toolkit_set_arp_err(akn_err_t err);

/* ---- TCP ---------------------------------------------------------------- */
void ui_port_net_toolkit_set_open_ports(const uint16_t *ports, size_t n);
void ui_port_net_toolkit_set_tcp_timeout(bool on);
int ui_port_net_toolkit_tcp_scans(void);

/* ---- DNS ---------------------------------------------------------------- */
void ui_port_net_toolkit_set_dns(const net_dns_response_t *resp, akn_err_t err);
int ui_port_net_toolkit_dns_lookups(void);
const char *ui_port_net_toolkit_last_dns_name(void);
net_dns_type_t ui_port_net_toolkit_last_dns_type(void);
