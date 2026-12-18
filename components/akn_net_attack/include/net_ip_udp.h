/*
 * net_ip_udp.h — pure IPv4/UDP header codec for the raw-L2 attack cores
 * (TASKS.md AKN-0023, ADR-0072). Builds and parses 20-octet IPv4 headers
 * (header checksum verified/computed) and 8-octet UDP datagrams (checksum 0
 * accepted on receive, checksum computed on transmit with the IPv4 pseudo
 * header). No ESP-IDF header, no clock, no radio call.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define NET_IPUDP_IPV4_HDR_LEN   20u
#define NET_IPUDP_PROTO_UDP 17u
#define NET_IPUDP_UDP_HDR_LEN    8u

/* Parsed view of one IPv4 packet; payload points into the caller's buffer. */
typedef struct {
    uint8_t ihl_bytes; /* 20..60 */
    uint8_t ttl;
    uint8_t proto;
    uint16_t id;
    uint16_t total_len;
    uint16_t frag; /* flags/offset field (0x4000 DF allowed; MF/offset checked by caller) */
    uint32_t src;  /* host order */
    uint32_t dst;  /* host order */
    const uint8_t *payload;
    size_t payload_len;
} net_ipudp_ipv4_t;

/* Ones-complement checksum over `len` octets (odd trailing octet padded with
 * zero), as used for the IPv4 header. Returns the checksum value to store in
 * the header; a header including its checksum sums to 0xFFFF. */
uint16_t net_ipudp_ipv4_checksum(const uint8_t *data, size_t len);

/*
 * Build one IPv4 packet: version 4, IHL 5, DSCP/ECN 0, total length
 * 20 + payload_len, `id`, flags 0, `ttl`, protocol `proto`, header checksum,
 * src/dst (host order) and payload. Returns the packet length, or 0 for a
 * bad argument (NULL payload with payload_len > 0, payload_len > 65515 or
 * short buffer).
 */
size_t net_ipudp_ipv4_build(uint8_t proto, uint32_t src, uint32_t dst, uint8_t ttl, uint16_t id,
                      const uint8_t *payload, size_t payload_len, uint8_t *out, size_t cap);

/*
 * Parse and validate one IPv4 packet: version 4, IHL 5..15, header length and
 * total length within `len`, and a valid header checksum. Fragmented packets
 * are returned with their frag field so the caller can refuse MF/offset.
 * Returns false for NULL/malformed input.
 */
bool net_ipudp_ipv4_parse(const uint8_t *buf, size_t len, net_ipudp_ipv4_t *out);

/* Parsed view of one UDP datagram; payload points into the caller's buffer. */
typedef struct {
    uint16_t sport;
    uint16_t dport;
    uint16_t length; /* UDP header + payload octets */
    const uint8_t *payload;
    size_t payload_len;
} net_ipudp_udp_t;

/*
 * Build one UDP datagram for IPv4: sport, dport, length 8 + payload_len,
 * pseudo-header checksum over src/dst (host order), protocol 17, length,
 * header and payload. A computed zero checksum is stored as 0xFFFF. Returns
 * the datagram length, or 0 for a bad argument (NULL payload with
 * payload_len > 0, payload_len > 65527 or short buffer).
 */
size_t net_ipudp_build(uint32_t src_ip, uint32_t dst_ip, uint16_t sport, uint16_t dport,
                     const uint8_t *payload, size_t payload_len, uint8_t *out, size_t cap);

/*
 * Parse and validate one UDP datagram for the given host-order IPv4 src/dst:
 * length field >= 8 and within `len`, and a checksum of 0 (not computed) or
 * a checksum that verifies with the IPv4 pseudo header. Returns false for
 * NULL/malformed input.
 */
bool net_ipudp_parse(const uint8_t *buf, size_t len, uint32_t src_ip, uint32_t dst_ip,
                   net_ipudp_udp_t *out);
