/*
 * akn_wifi_transport.h — the ESP32-S3's own Wi-Fi in promiscuous receive mode
 * (TASKS.md AKN-1005, ADR-0027, ADR-0028; AKN-0004, ADR-0052): the only code in
 * the tree that calls esp_wifi. It brings the radio up on demand, tunes a
 * 2.4 GHz channel, and hands received 802.11 frames (with their RSSI, channel,
 * capture timestamp, on-air length and truncation flag) to the caller. The
 * radio is opened lazily by the service on app entry, never at boot (ADR-0028).
 * The emulator test image substitutes this component with one built on a
 * test-only fake.
 *
 * Receive-first by construction: there is NO transmit, inject, or raw-send call
 * here, and none is reachable through it (ADR-0027 §3, ADR-0049). The offensive
 * half of comparable tools — deauth, beacon spam, any frame injection — lives
 * in components/akn_wifi_attack (open on its own), not here
 * (docs/SECURITY_SCOPE.md §3).
 *
 * One caller at a time: the akn_wifi service task.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/*
 * Bytes of a captured frame kept: 2346 octets, the documented maximum 802.11
 * MPDU length (2304-octet MSDU plus MAC header, LLC/SNAP and FCS). A frame
 * longer than this is copied only up to this bound and marked truncated; the
 * service never parses such a record.
 */
#define AKN_WIFI_FRAME_MAX             2346u

/* Fixed RX queue budget (AKN-0004, ADR-0052): 4 frames x 2560 B <= 10 KiB. */
#define AKN_WIFI_RX_QUEUE_LEN          4u
#define AKN_WIFI_RX_QUEUE_BUDGET_BYTES (AKN_WIFI_RX_QUEUE_LEN * 2560u)

/* One received frame handed from the promiscuous callback to the service task. */
typedef struct {
    uint64_t timestamp_us; /* esp_timer microseconds at capture */
    uint16_t len;          /* captured octets in data (1..AKN_WIFI_FRAME_MAX) */
    uint16_t wire_len;     /* on-air frame length reported by the radio, incl. FCS */
    int8_t rssi;           /* dBm */
    uint8_t channel;       /* 1..14 */
    bool truncated;        /* true when wire_len > len or the caller's cap was smaller */
    uint8_t data[AKN_WIFI_FRAME_MAX];
} akn_wifi_rx_frame_t;

/*
 * Bring the Wi-Fi radio up in promiscuous receive mode (station interface, no
 * association, no transmit). AKN_OK once it is receiving; an error, with the
 * radio left down, if the SoC's Wi-Fi does not initialise. Idempotent: a second
 * open while open is AKN_OK.
 */
akn_err_t akn_wifi_transport_open(void);

/* Stop promiscuous receive and bring the radio down. Safe whether or not open. */
void akn_wifi_transport_close(void);

/* Tune to a 2.4 GHz channel (1..14). AKN_ERR_INVALID_ARG outside that range,
 * AKN_ERR_STATE when closed. */
akn_err_t akn_wifi_transport_set_channel(uint8_t channel);

/*
 * Take one received frame into *out (non-NULL). Returns true and fills out->len,
 * out->wire_len, out->rssi, out->channel, out->timestamp_us, out->truncated and
 * out->data[0..len) when a frame arrived; false when none arrived within
 * timeout_ms or the transport is closed. Never blocks longer than timeout_ms.
 * Complete frames up to AKN_WIFI_FRAME_MAX are copied in full; a frame larger
 * than AKN_WIFI_FRAME_MAX (or than the fixed queue budget) is copied truncated
 * with truncated set and wire_len carrying the on-air length. out may be reused
 * between calls; no bytes past out->len are meaningful.
 */
bool akn_wifi_transport_rx(akn_wifi_rx_frame_t *out, uint32_t timeout_ms);
