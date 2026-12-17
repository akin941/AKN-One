/*
 * akn_net_attack_port.h — target port API for akn_net_attack (TASKS.md
 * AKN-0022, ADR-0071): an unassociated WIFI_MODE_STA radio tuned to one
 * channel, raw 802.11 data frame TX (esp_wifi_80211_tx) and promiscuous RX
 * (mgmt+data+ctrl filter) into a bounded queue. Target-only: no ESP-IDF
 * header is exposed here, so host UI tests substitute this API with a fake
 * port. Nothing starts at boot; open/close are symmetric and always return
 * the radio to a stopped, non-promiscuous, deinitialised state.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define AKN_NET_ATTACK_CHANNEL_MIN  1u
#define AKN_NET_ATTACK_CHANNEL_MAX  14u
#define AKN_NET_ATTACK_RX_FRAME_MAX 2346u
#define AKN_NET_ATTACK_RX_QUEUE_LEN 4u

typedef struct {
    bool open;         /* radio initialised, started and tuned */
    bool monitor;      /* promiscuous receive enabled */
    uint8_t channel;   /* 1..14 while open, 0 otherwise */
    uint32_t tx_ok;    /* frames accepted by esp_wifi_80211_tx since open */
    uint32_t tx_err;   /* failed transmit calls since open */
    uint32_t rx_count; /* frames copied into the RX queue since open */
} akn_net_attack_port_stats_t;

typedef struct {
    uint64_t timestamp_us;
    uint16_t len;
    uint16_t wire_len;
    int8_t rssi;
    uint8_t channel;
    bool truncated;
    uint8_t data[AKN_NET_ATTACK_RX_FRAME_MAX];
} akn_net_attack_rx_frame_t;

/*
 * Open the radio lazily on `channel` (1..14): default event loop (tolerating
 * an existing one), esp_wifi_init with RAM storage, WIFI_MODE_STA as an
 * unassociated station interface (no esp_wifi_connect, no station config;
 * esp_wifi_80211_tx requires STA/AP/APSTA, ADR-0069), start, promiscuous off,
 * RX filter/callback staged and channel tuned. Retunes when already open.
 * AKN_ERR_INVALID_ARG for a bad channel; AKN_ERR_IO if the radio fails.
 */
akn_err_t akn_net_attack_open(uint8_t channel);

/* Leave promiscuous, stop and deinitialise; safe whether or not open. */
void akn_net_attack_close(void);

/* Retune an open radio. AKN_ERR_INVALID_ARG for a bad channel,
 * AKN_ERR_STATE while closed, AKN_ERR_IO on a radio failure. */
akn_err_t akn_net_attack_set_channel(uint8_t channel);

/* Send one raw frame on the station interface; len is a byte count.
 * AKN_ERR_STATE while closed; AKN_ERR_INVALID_ARG for NULL or a length
 * outside 1..2346; AKN_ERR_IO on transmit failure. Counters update either
 * way. */
akn_err_t akn_net_attack_tx(const uint8_t *frame, size_t len);

/* Enable (!=0) or disable (0) promiscuous receive; disabling while closed is
 * AKN_OK and idempotent so enable/disable pairs stay symmetric. */
akn_err_t akn_net_attack_monitor(int enable);

/* Take the oldest received frame without blocking; false when empty, not
 * monitoring or out is NULL. */
bool akn_net_attack_rx_poll(akn_net_attack_rx_frame_t *out);

/* Copy a consistent snapshot of the port state/counters (NULL ignored). */
void akn_net_attack_port_stats(akn_net_attack_port_stats_t *out);
