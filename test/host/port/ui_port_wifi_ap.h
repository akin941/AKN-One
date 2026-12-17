/*
 * ui_port_wifi_ap.h — host UI test port: fake AP/HTTP/DNS port and tick
 * source for the real Wi-Fi Evil Twin app (TASKS.md AKN-0008, ADR-0059).
 * Records opens/closes/configuration and injected POSTs, can inject an open
 * failure or a client count, and reports the tick source state.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "portal_core.h"
#include "portal_ctrl.h"

void ui_port_wifi_ap_reset(void);
void ui_port_wifi_ap_fail_open(akn_err_t err);
void ui_port_wifi_ap_set_clients(uint16_t clients);
void ui_port_wifi_ap_set_timestamp(uint64_t ms);
unsigned ui_port_wifi_ap_opens(void);
unsigned ui_port_wifi_ap_closes(void);
bool ui_port_wifi_ap_is_open(void);
bool ui_port_wifi_ap_tick_running(void);
const portal_cfg_t *ui_port_wifi_ap_last_cfg(void);

/* Deliver a form POST as the HTTP server would: parse with
 * portal_form_parse() and hand the capture to the app callback. Returns the
 * parse error (no callback on error) or AKN_ERR_STATE when not open. */
akn_err_t ui_port_wifi_ap_post(const char *client_ip, const char *body, size_t len);
