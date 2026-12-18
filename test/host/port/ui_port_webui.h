/*
 * ui_port_webui.h — host UI test port: fake Web UI softAP/HTTP port and
 * tick source for the real Web: UI app (TASKS.md AKN-0037, ADR-0085).
 * Records opens/closes/tick state, can fail open, and lets the test set the
 * credentials, station count and last request status/age.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "akn_err.h"

void ui_port_webui_reset(void);
void ui_port_webui_fail_open(akn_err_t err);
void ui_port_webui_set_station_count(uint16_t count);
void ui_port_webui_set_request(uint16_t status, uint32_t age_s);
void ui_port_webui_set_credentials(const char *ssid, const char *password);
unsigned ui_port_webui_opens(void);
unsigned ui_port_webui_closes(void);
bool ui_port_webui_is_open(void);
bool ui_port_webui_tick_running(void);
unsigned ui_port_webui_wifi_stops(void);
