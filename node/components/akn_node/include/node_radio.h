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
#define NODE_RADIO_RX_FRAME_MAX 600u
#define NODE_RADIO_PROMISC_QUEUE_LEN 8u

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
    uint32_t rx_dropped;
    uint8_t channel;
} node_radio_stats_t;

typedef struct {
    uint16_t len;
    int8_t rssi;
    uint8_t data[NODE_RADIO_RX_FRAME_MAX];
} node_radio_rx_frame_t;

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

/*
 * Promiscuous 802.11 RX for passive capture (AKN-0032): only during an active
 * command. Enables management+data+control filtering and a bounded RX queue
 * serviced by the caller; stop disables promiscuous mode and clears the queue
 * (symmetric). No frame is transmitted. Rejected/overflowed frames increment
 * rx_dropped.
 */
akn_err_t node_radio_promisc_start(void);
void node_radio_promisc_stop(void);
bool node_radio_promisc_active(void);
bool node_radio_promisc_poll(node_radio_rx_frame_t *out);
