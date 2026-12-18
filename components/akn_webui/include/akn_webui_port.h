/*
 * akn_webui_port.h — ESP32-S3 softAP + lwIP TCP port for the AKN ONE Web UI
 * (TASKS.md AKN-0037, ADR-0085). Target-only: port/webui_port.c is the only
 * file in the firmware that starts a softAP for the Web UI, configures the
 * AP netif and calls lwIP BSD sockets for it.
 *
 * Opening is lazy and explicit (akn_webui_open() from the Web UI app), never
 * at boot. It starts a WPA2-PSK softAP named "AKN-ONE" on 192.168.4.1/24
 * (the ESP-IDF default AP netif brings its DHCP server), loads or creates the
 * 8-character unambiguous passphrase in NVS (namespace "akn_webui", key
 * "ap_pass"; RAM fallback if NVS is unavailable), and serves the HTTP core on
 * TCP/80 from a separate task: at most 4 concurrent clients, 8 s per
 * connection, 8 KB request slots and one response buffer in PSRAM (internal
 * fallback). The same passphrase is the web login password; it is shown on
 * the device screen and never logged.
 *
 * Single radio: while open this AP owns the S3's Wi-Fi radio. The app calls
 * akn_wifi_stop() before opening, and since only one app runs at a time no
 * other Wi-Fi app (evil twin/deauth/STA) can run concurrently; BLE is a
 * separate controller and is unaffected. akn_webui_close() stops sockets,
 * task and softAP and frees the buffers; idempotent.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define AKN_WEBUI_SSID         "AKN-ONE"
#define AKN_WEBUI_IP           "192.168.4.1"
#define AKN_WEBUI_PASSWORD_LEN 8u

typedef struct {
    bool open;          /* softAP + HTTP server up */
    bool http_running;  /* server task running */
    bool has_request;   /* at least one HTTP request handled */
    uint16_t station_count; /* stations associated with the AP */
    uint32_t requests;  /* HTTP requests handled since open */
    uint32_t rejects;   /* responses >= 400 since open */
    uint16_t last_status; /* HTTP status of the last request */
    uint32_t last_request_age_s; /* seconds since the last request (0 if none) */
    char ssid[sizeof(AKN_WEBUI_SSID)];
    char password[AKN_WEBUI_PASSWORD_LEN + 1u]; /* screen only; never log */
} akn_webui_stats_t;

/*
 * Open the softAP + HTTP server on 192.168.4.1:80. AKN_ERR_STATE when
 * already open, AKN_ERR_NO_MEM when the buffers/task cannot be allocated,
 * AKN_ERR_IO on a radio/netif/socket/HTTP start failure (everything already
 * started is torn down first). Never called at boot.
 */
akn_err_t akn_webui_open(void);

/* Stop the HTTP server, close sockets, stop/deinit the softAP, destroy the
 * AP netif and free the buffers. Idempotent and safe when never opened. */
void akn_webui_close(void);

/* Snapshot the port state, counters, credentials (for the screen) and the
 * associated station count. NULL is ignored. */
void akn_webui_stats(akn_webui_stats_t *out);
