/*
 * akn_wifi_ap_port.h — the ESP32-S3 evil-twin access-point port for
 * akn_wifi_attack (TASKS.md AKN-0008, ADR-0059). Target-only and the only
 * place that starts a softAP, an HTTP server and the captive DNS responder.
 *
 * akn_wifi_ap_open() validates the configuration, starts the softAP on the
 * requested channel (open or WPA2-PSK) with the portal IP (default
 * 192.168.4.1), then starts the HTTP server (GET wildcard serves the portal
 * template, POST /submit captures a form and hands it to the callback) and
 * the UDP/53 DNS responder bound to the AP address. Everything it starts is
 * stopped symmetrically by akn_wifi_ap_close(); on any start failure the
 * partial resources are torn down before returning an error. Nothing runs
 * until akn_wifi_ap_open() is called — never at boot.
 *
 * The radio calls here (esp_wifi_set_mode AP, esp_wifi_set_config,
 * esp_wifi_start/stop/deinit, esp_wifi_ap_get_sta_list) are listed in the
 * attack port allowlist of scripts/check_radio_policy.py.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "portal_core.h"
#include "portal_ctrl.h"

#define AKN_WIFI_AP_PORTAL_IP "192.168.4.1"

/* Called from the HTTP server context for each accepted form POST. The
 * capture is valid only during the call; copy it if it must outlive it. */
typedef void (*akn_wifi_ap_capture_cb)(void *ctx, const portal_capture_t *capture);

typedef struct {
    bool open;
    bool http_running;
    bool dns_running;
    uint32_t http_requests;
    uint32_t http_posts;
    uint32_t http_rejects;
    uint32_t dns_queries;
    uint32_t dns_answers;
} akn_wifi_ap_stats_t;

/*
 * Open the AP, HTTP portal and DNS responder with cfg (validated with
 * portal_cfg_validate()). Returns AKN_ERR_INVALID_ARG for bad cfg/NULL,
 * AKN_ERR_STATE when already open, AKN_ERR_NO_MEM if the DNS task cannot be
 * created, AKN_ERR_IO for a radio/network/server start failure (all started
 * pieces are torn down first). `cb` may be NULL (captures are then counted
 * but not handed anywhere).
 */
akn_err_t akn_wifi_ap_open(const portal_cfg_t *cfg, akn_wifi_ap_capture_cb cb, void *ctx);

/* Stop HTTP, DNS and the softAP in reverse order and release the netif;
 * idempotent, safe when never opened. */
void akn_wifi_ap_close(void);

/* Number of stations currently associated with the softAP.
 * AKN_ERR_INVALID_ARG for NULL; AKN_ERR_STATE when the AP is not open;
 * AKN_ERR_IO when the query fails. */
akn_err_t akn_wifi_ap_client_count(uint16_t *out);

/* Copy up to cap associated station MAC addresses (6 bytes each) and write
 * the associated count to *count. AKN_ERR_INVALID_ARG for NULL out/count or
 * cap > 0 with NULL macs; AKN_ERR_STATE when not open; AKN_ERR_IO on query
 * failure. */
akn_err_t akn_wifi_ap_client_list(uint8_t (*macs)[6], size_t cap, uint16_t *count);

/* Snapshot the port flags and counters (no radio call). NULL is ignored. */
void akn_wifi_ap_stats(akn_wifi_ap_stats_t *out);
