/*
 * node_radio.h — ESP32-C3 Wi-Fi/raw-802.11 radio port for the helper node
 * (AKN-0029, ADR-0076). The only esp_wifi caller in the node firmware: opens
 * an unassociated WIFI_MODE_STA interface (never calls esp_wifi_connect and
 * writes no station config; esp_wifi_80211_tx requires STA/AP/APSTA mode,
 * ADR-0069), tunes the channel, transmits deauth/beacon frames built by the
 * shared pure dot11_mgmt.c, runs bounded active scans and counts TX outcomes.
 * ESP-NOW shares this radio's channel/PHY, so tuning for an operation moves
 * the ESP-NOW link with it; node_cmd switches back to the control channel
 * after the operation.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NODE_RADIO_CHANNEL_MIN  1u
#define NODE_RADIO_CHANNEL_MAX  14u
#define NODE_RADIO_MAX_SCAN_APS 32u
#define NODE_RADIO_SSID_MAX     32u

typedef struct {
    uint8_t bssid[6];
    uint8_t channel;
    int8_t rssi;
    uint8_t flags;
    uint8_t ssid_len;
    uint8_t ssid[NODE_RADIO_SSID_MAX];
} node_radio_ap_t;

typedef struct {
    uint32_t tx_ok;
    uint32_t tx_err;
    uint8_t channel;
} node_radio_stats_t;

/* Bring the radio up in unassociated WIFI_MODE_STA and tune channel (1..14).
 * No frame is transmitted at boot; safe to call once. */
akn_err_t node_radio_init(uint8_t channel);

/* Tune the radio (and with it the ESP-NOW channel). */
akn_err_t node_radio_set_channel(uint8_t channel);

/* Current channel (0 before init). */
uint8_t node_radio_channel(void);

/* Transmit one already-built frame via esp_wifi_80211_tx; updates the counters. */
akn_err_t node_radio_tx_frame(const uint8_t *frame, size_t len);

/* Build and transmit one deauth (spoofed AP TA/BSSID) on channel. */
akn_err_t node_radio_send_deauth(const uint8_t bssid[6], const uint8_t client[6], bool broadcast,
                                 uint8_t channel, uint8_t reason);

/* Build and transmit one beacon on channel (interval_tu is the beacon field). */
akn_err_t node_radio_send_beacon(const uint8_t bssid[6], const uint8_t *ssid, uint8_t ssid_len,
                                 uint8_t channel, uint16_t interval_tu);

/*
 * Bounded active scan (up to NODE_PROTO_SCAN_TIMEOUT_MS / 32 APs). Blocking;
 * restores the channel afterwards. out_count is the number of records copied
 * (0..max_aps).
 */
akn_err_t node_radio_scan(node_radio_ap_t *out, size_t max_aps, size_t *out_count);

/* Copy the TX counters and current channel. */
void node_radio_stats(node_radio_stats_t *out);
