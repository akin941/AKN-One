/*
 * net_l2.h — pure 802.11 data-frame builder/parser (AKN-0022, ADR-0071).
 *
 * Builds a 24-octet non-QoS data frame (Frame Control with ToDS/FromDS bits,
 * duration, addr1/addr2/addr3, sequence control) followed by the LLC/SNAP
 * header (AA AA 03 00 00 00 + EtherType) and the payload. Parses received
 * promiscuous-mode frames: data subtypes, optional WDS address 4, QoS control
 * and HT control offsets, bounds-checked LLC/SNAP extraction. Pure: no
 * ESP-IDF header and no radio call; the radio port calls these functions.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_L2_MAC_LEN     6u
#define NET_L2_HDR_LEN     24u /* non-QoS, non-WDS data header */
#define NET_L2_HDR_WDS_LEN 30u /* ToDS + FromDS adds address 4 */
#define NET_L2_QOS_LEN     2u
#define NET_L2_HT_LEN      4u
#define NET_L2_LLC_LEN     8u
#define NET_L2_MAX_PAYLOAD 1500u
#define NET_L2_FRAME_MAX                                                                           \
    (NET_L2_HDR_WDS_LEN + NET_L2_QOS_LEN + NET_L2_HT_LEN + NET_L2_LLC_LEN + NET_L2_MAX_PAYLOAD)

#define NET_L2_ETHERTYPE_IPV4 0x0800u
#define NET_L2_ETHERTYPE_ARP  0x0806u

/* Frame Control byte 0: protocol version 0, type data (2), subtype 0. */
#define NET_L2_FC_DATA        0x08u
/* Frame Control byte 1 flag bits. */
#define NET_L2_FC_TO_DS       0x01u
#define NET_L2_FC_FROM_DS     0x02u
#define NET_L2_FC_PROTECTED   0x40u
#define NET_L2_FC_ORDER       0x80u

/* Parsed view of one received 802.11 data frame. Pointers point into the
 * caller's buffer; they are NULL when the field is absent or the frame is
 * truncated. */
typedef struct {
    uint8_t fc0;
    uint8_t fc1;
    uint8_t subtype;
    bool to_ds;
    bool from_ds;
    bool qos;
    bool htc;
    bool protected_frame;
    const uint8_t *addr1; /* RA / DA */
    const uint8_t *addr2; /* TA / SA */
    const uint8_t *addr3; /* DA / SA / BSSID depending on DS bits */
    const uint8_t *addr4; /* WDS only */
    uint16_t seq_ctrl;
    size_t header_len;
    bool has_snap; /* LLC/SNAP AA AA 03 00 00 00 followed by EtherType */
    uint16_t ethertype;
    const uint8_t *payload;
    size_t payload_len;
} net_l2_data_t;

/*
 * Build one 802.11 data frame into out[0..n-1]: 24-octet header (FC data,
 * ToDS/FromDS bits, zero duration, addr1/2/3, seq_ctrl little-endian), the
 * LLC/SNAP header AA AA 03 00 00 00 + EtherType big-endian, then payload.
 * addr1/2/3 and payload (when payload_len > 0) must be non-NULL; WDS
 * (to_ds && from_ds) is refused because it needs address 4. payload_len is
 * bounded by NET_L2_MAX_PAYLOAD. Returns the frame length, or 0 for a bad
 * argument or short buffer.
 */
size_t net_l2_build_data(bool to_ds, bool from_ds, const uint8_t addr1[NET_L2_MAC_LEN],
                         const uint8_t addr2[NET_L2_MAC_LEN], const uint8_t addr3[NET_L2_MAC_LEN],
                         uint16_t seq_ctrl, uint16_t ethertype, const uint8_t *payload,
                         size_t payload_len, uint8_t *out, size_t cap);

/*
 * Parse one 802.11 frame as data. Returns false for NULL/short input, a
 * non-data type, a protected frame (payload encrypted) or a truncated
 * header/LLC/SNAP. On success out describes the addresses, QoS/HT header
 * offsets, SNAP EtherType and payload view. A frame without an LLC/SNAP
 * header parses with has_snap false and payload NULL/0. All offsets are
 * bounds-checked against len.
 */
bool net_l2_parse_data(const uint8_t *frame, size_t len, net_l2_data_t *out);
