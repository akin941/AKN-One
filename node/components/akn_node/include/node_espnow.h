/*
 * node_espnow.h — ESP-NOW transport for the helper node (AKN-0029, ADR-0076).
 * The only esp_now caller in the node firmware: initializes ESP-NOW with the
 * broadcast peer, receives frames from any sender, queues them for the command
 * loop (the receiver callback runs in the Wi-Fi task and must not block) and
 * sends replies (<= 250 octets) to the broadcast address.
 *
 * Honest limit: ESP-NOW is unencrypted here (no session/key); lab use only.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NODE_ESPNOW_MAX_FRAME 250u
#define NODE_ESPNOW_QUEUE_LEN 8u

/* Initialize ESP-NOW and register the receive callback + broadcast peer.
 * Call after node_radio_init(): Wi-Fi must be initialized and started. */
akn_err_t node_espnow_init(void);

/* Send one frame to the broadcast peer; len must be 1..250. */
akn_err_t node_espnow_send(const uint8_t *data, size_t len);

/* Send one frame to a specific peer (the peer is added on first use). */
akn_err_t node_espnow_send_to(const uint8_t mac[6], const uint8_t *data, size_t len);

/* Pop one received frame (non-blocking); returns false when the queue is empty.
 * src receives the sender MAC (6 bytes) when has_src is non-NULL. */
bool node_espnow_poll(uint8_t *out, size_t cap, size_t *out_len, uint8_t *src);
