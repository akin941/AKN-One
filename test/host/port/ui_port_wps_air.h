/*
 * ui_port_wps_air.h — host UI test port: fake akn_wps_air_port for the real
 * WiFi: WPS PIN app (TASKS.md AKN-0034, ADR-0082). Drives the real pure
 * wps_pin scanner with scripted split/single outcomes, a deterministic stage
 * walk (auth/assoc/EAPOL/M1..M8), and records opens/closes/target. No radio,
 * no esp_wifi; the fake also defines wps_tick_start/stop so host tests drive
 * AKN_EVT_TICK themselves.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#include "akn_err.h"

typedef enum {
    UI_WPS_SCENE_SPLIT_SUCCESS = 0,
    UI_WPS_SCENE_SPLIT_FAIL,
    UI_WPS_SCENE_SINGLE_SUCCESS,
    UI_WPS_SCENE_SINGLE_NACK,
    UI_WPS_SCENE_SINGLE_LOCKED,
    UI_WPS_SCENE_SINGLE_TIMEOUT,
    UI_WPS_SCENE_ERROR,
    UI_WPS_SCENE_UNAVAILABLE,
} ui_wps_scene_t;

void ui_port_wps_air_reset(void);
void ui_port_wps_air_set_scene(ui_wps_scene_t scene);
void ui_port_wps_air_set_ap(const char *pin, const char *ssid, const char *psk);
void ui_port_wps_air_set_retry_ms(uint32_t ms);
/* Number of stages per attempt (default 9: auth..M8 done); 1 finishes in one step. */
void ui_port_wps_air_set_stages(unsigned stages);

unsigned ui_port_wps_air_opens(void);
unsigned ui_port_wps_air_closes(void);
bool ui_port_wps_air_is_open(void);
bool ui_port_wps_air_tick_running(void);
const uint8_t *ui_port_wps_air_last_bssid(void);
uint8_t ui_port_wps_air_last_channel(void);
uint32_t ui_port_wps_air_last_pin_attempts(void);
bool ui_port_wps_air_single_started(void);
