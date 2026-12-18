/*
 * akn_node_link_port.h — target port API for akn_node_link (TASKS.md
 * AKN-0030, ADR-0077): the main firmware's ESP-NOW helper-node link.
 *
 * Target-only: no ESP-IDF header is exposed here, so host UI tests and the
 * emulator radio image substitute this API with a fake port. The port lazily
 * opens the S3's Wi-Fi radio in unassociated WIFI_MODE_STA (no connect, RAM
 * storage; ESP-NOW shares the Wi-Fi radio/channel), initialises ESP-NOW with
 * the broadcast peer and known unicast node MACs (at most 20 peers total),
 * sends frames of at most 250 octets and queues received frames for the app.
 * Close is symmetric (ESP-NOW deinit, Wi-Fi stop/deinit); nothing starts at
 * boot. ESP-NOW is plain/unencrypted: lab channel and owned devices only.
 * Single radio: while this port is open the Node link owns the Wi-Fi radio.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"

#define AKN_NODE_LINK_CHANNEL_MIN    1u
#define AKN_NODE_LINK_CHANNEL_MAX    14u
#define AKN_NODE_LINK_MAX_FRAME      250u
#define AKN_NODE_LINK_RX_QUEUE_LEN   8u
#define AKN_NODE_LINK_MAX_PEERS      20u

typedef struct {
    uint64_t timestamp_us;
    uint16_t len;
    bool has_src;
    uint8_t src_mac[6];
    bool has_rssi;
    int8_t rssi;
    uint8_t data[AKN_NODE_LINK_MAX_FRAME];
} akn_node_link_rx_t;

typedef struct {
    bool open;
    uint8_t channel;
    uint32_t tx_ok;
    uint32_t tx_err;
    uint32_t rx_count;
    uint8_t peers;
} akn_node_link_port_stats_t;

/*
 * Open the radio lazily on the control channel (1..14): default event loop
 * (tolerating an existing one), esp_wifi_init with RAM storage,
 * WIFI_MODE_STA unassociated (no connect, no station config), esp_wifi_start,
 * channel tune, esp_now_init, receive/send callbacks and the broadcast peer.
 * Retunes when already open. AKN_ERR_INVALID_ARG for a bad channel,
 * AKN_ERR_NO_MEM when the RX queue cannot be created, AKN_ERR_IO on a radio
 * or ESP-NOW failure (the radio is torn down again).
 */
akn_err_t akn_node_link_open(uint8_t channel);

/* Symmetric teardown: ESP-NOW callbacks/unregister + deinit, Wi-Fi stop and
 * deinit; safe whether or not open. */
void akn_node_link_close(void);

/* Retune the open radio (control channel). AKN_ERR_INVALID_ARG for a bad
 * channel, AKN_ERR_STATE while closed, AKN_ERR_IO on a radio failure. */
akn_err_t akn_node_link_set_channel(uint8_t channel);

/* Send one frame: dst_mac NULL is the broadcast peer, otherwise a unicast
 * node MAC (added as a peer on demand within the 20-peer limit). len is
 * 1..250. AKN_ERR_STATE while closed; AKN_ERR_INVALID_ARG for NULL/length;
 * AKN_ERR_NO_SPACE when the peer table is full; AKN_ERR_IO on failure. */
akn_err_t akn_node_link_send(const uint8_t *dst_mac, const uint8_t *frame, size_t len);

/* Add/remove an explicit unicast peer (the broadcast peer is fixed). Used by
 * the port itself on send and available to callers that want to pre-add the
 * discovered node MACs; at most 20 peers including broadcast. */
akn_err_t akn_node_link_peer_add(const uint8_t mac[6]);
akn_err_t akn_node_link_peer_remove(const uint8_t mac[6]);

/* Take the oldest received frame without blocking; false when empty, closed
 * or out is NULL. */
bool akn_node_link_rx_poll(akn_node_link_rx_t *out);

/* Copy a consistent snapshot of the port state and counters (NULL ignored). */
void akn_node_link_port_stats(akn_node_link_port_stats_t *out);
