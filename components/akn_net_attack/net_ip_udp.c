/*
 * net_ip_udp.c — pure IPv4/UDP header codec (net_ip_udp.h, TASKS.md
 * AKN-0023, ADR-0072). No ESP-IDF header, no clock, no radio call.
 */
#include "net_ip_udp.h"

#include <string.h>

static void put_u16be(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static uint16_t rd_u16be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static void put_u32be(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)((v >> 24) & 0xFFu);
    p[1] = (uint8_t)((v >> 16) & 0xFFu);
    p[2] = (uint8_t)((v >> 8) & 0xFFu);
    p[3] = (uint8_t)(v & 0xFFu);
}

static uint32_t rd_u32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static uint32_t sum_bytes(uint32_t sum, const uint8_t *data, size_t len)
{
    size_t i = 0u;
    for (; i + 1u < len; i += 2u) {
        sum += ((uint32_t)data[i] << 8) | (uint32_t)data[i + 1u];
    }
    if (i < len) {
        sum += (uint32_t)data[i] << 8;
    }
    return sum;
}

static uint16_t fold_sum(uint32_t sum)
{
    while ((sum >> 16) != 0u) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    return (uint16_t)~sum;
}

uint16_t net_ipudp_ipv4_checksum(const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0u) {
        return 0u;
    }
    return fold_sum(sum_bytes(0u, data, len));
}

size_t net_ipudp_ipv4_build(uint8_t proto, uint32_t src, uint32_t dst, uint8_t ttl, uint16_t id,
                      const uint8_t *payload, size_t payload_len, uint8_t *out, size_t cap)
{
    if (out == NULL || (payload == NULL && payload_len > 0u) || payload_len > 65515u) {
        return 0u;
    }
    size_t total = NET_IPUDP_IPV4_HDR_LEN + payload_len;
    if (cap < total) {
        return 0u;
    }
    memset(out, 0, NET_IPUDP_IPV4_HDR_LEN);
    out[0] = 0x45u; /* version 4, IHL 5 */
    out[1] = 0x00u;
    put_u16be(&out[2], (uint16_t)total);
    put_u16be(&out[4], id);
    put_u16be(&out[6], 0u);
    out[8] = ttl;
    out[9] = proto;
    put_u16be(&out[10], 0u); /* checksum placeholder */
    put_u32be(&out[12], src);
    put_u32be(&out[16], dst);
    uint16_t csum = net_ipudp_ipv4_checksum(out, NET_IPUDP_IPV4_HDR_LEN);
    put_u16be(&out[10], csum);
    if (payload_len > 0u) {
        memcpy(&out[NET_IPUDP_IPV4_HDR_LEN], payload, payload_len);
    }
    return total;
}

bool net_ipudp_ipv4_parse(const uint8_t *buf, size_t len, net_ipudp_ipv4_t *out)
{
    if (buf == NULL || out == NULL || len < NET_IPUDP_IPV4_HDR_LEN) {
        return false;
    }
    if ((buf[0] >> 4) != 4u) {
        return false;
    }
    size_t ihl = (size_t)(buf[0] & 0x0Fu) * 4u;
    if (ihl < NET_IPUDP_IPV4_HDR_LEN || ihl > len) {
        return false;
    }
    uint16_t total = rd_u16be(&buf[2]);
    if (total < ihl || (size_t)total > len) {
        return false;
    }
    uint32_t sum = sum_bytes(0u, buf, ihl);
    while ((sum >> 16) != 0u) {
        sum = (sum & 0xFFFFu) + (sum >> 16);
    }
    if ((uint16_t)sum != 0xFFFFu) {
        return false;
    }
    memset(out, 0, sizeof(*out));
    out->ihl_bytes = (uint8_t)ihl;
    out->ttl = buf[8];
    out->proto = buf[9];
    out->id = rd_u16be(&buf[4]);
    out->total_len = total;
    out->frag = rd_u16be(&buf[6]);
    out->src = rd_u32be(&buf[12]);
    out->dst = rd_u32be(&buf[16]);
    out->payload = &buf[ihl];
    out->payload_len = (size_t)total - ihl;
    return true;
}

size_t net_ipudp_build(uint32_t src_ip, uint32_t dst_ip, uint16_t sport, uint16_t dport,
                     const uint8_t *payload, size_t payload_len, uint8_t *out, size_t cap)
{
    if (out == NULL || (payload == NULL && payload_len > 0u) || payload_len > 65527u) {
        return 0u;
    }
    size_t total = NET_IPUDP_UDP_HDR_LEN + payload_len;
    if (cap < total) {
        return 0u;
    }
    put_u16be(&out[0], sport);
    put_u16be(&out[2], dport);
    put_u16be(&out[4], (uint16_t)total);
    put_u16be(&out[6], 0u); /* checksum placeholder */
    if (payload_len > 0u) {
        memcpy(&out[NET_IPUDP_UDP_HDR_LEN], payload, payload_len);
    }

    uint32_t sum = 0u;
    sum += (src_ip >> 16) & 0xFFFFu;
    sum += src_ip & 0xFFFFu;
    sum += (dst_ip >> 16) & 0xFFFFu;
    sum += dst_ip & 0xFFFFu;
    sum += (uint32_t)NET_IPUDP_PROTO_UDP;
    sum += (uint32_t)(uint16_t)total;
    sum = sum_bytes(sum, out, total);
    uint16_t csum = fold_sum(sum);
    if (csum == 0u) {
        csum = 0xFFFFu;
    }
    put_u16be(&out[6], csum);
    return total;
}

bool net_ipudp_parse(const uint8_t *buf, size_t len, uint32_t src_ip, uint32_t dst_ip,
                   net_ipudp_udp_t *out)
{
    if (buf == NULL || out == NULL || len < NET_IPUDP_UDP_HDR_LEN) {
        return false;
    }
    uint16_t ulen = rd_u16be(&buf[4]);
    if (ulen < NET_IPUDP_UDP_HDR_LEN || (size_t)ulen > len) {
        return false;
    }
    uint16_t csum = rd_u16be(&buf[6]);
    if (csum != 0u) {
        uint32_t sum = 0u;
        sum += (src_ip >> 16) & 0xFFFFu;
        sum += src_ip & 0xFFFFu;
        sum += (dst_ip >> 16) & 0xFFFFu;
        sum += dst_ip & 0xFFFFu;
        sum += (uint32_t)NET_IPUDP_PROTO_UDP;
        sum += (uint32_t)ulen;
        sum = sum_bytes(sum, buf, ulen);
        while ((sum >> 16) != 0u) {
            sum = (sum & 0xFFFFu) + (sum >> 16);
        }
        if ((uint16_t)sum != 0xFFFFu) {
            return false;
        }
    }
    memset(out, 0, sizeof(*out));
    out->sport = rd_u16be(&buf[0]);
    out->dport = rd_u16be(&buf[2]);
    out->length = ulen;
    out->payload = &buf[NET_IPUDP_UDP_HDR_LEN];
    out->payload_len = (size_t)ulen - NET_IPUDP_UDP_HDR_LEN;
    return true;
}
