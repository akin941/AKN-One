/*
 * net_attack_port_fake.c — test substitute for the raw-L2 ARP/DNS/DHCP attack
 * port (TASKS.md AKN-0022/0023, ADR-0071/0072; radio test image only). Same
 * API without esp_wifi, 802.11 RF or promiscuous hardware: open tunes a
 * recorded channel, tx counts frames (classifying ARP, DNS-port and
 * DHCP-port IPv4 packets for the close line), monitor stages one canned
 * victim -> gateway UDP/53 DNS query (example.test) for the RX/spoof/forward
 * path, and close logs the paired lifecycle with the TX counters. Integration
 * evidence only: no frame is on the air and no ARP cache, DNS answer or DHCP
 * lease is modified.
 */
#include "akn_net_attack_port.h"

#include <stdio.h>
#include <string.h>

#include "net_ip_udp.h"
#include "net_l2.h"

static bool s_open;
static bool s_monitor;
static uint8_t s_channel;
static uint32_t s_opens;
static uint32_t s_closes;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;
static uint32_t s_rx_count;
static uint32_t s_arp_tx;
static uint32_t s_dns_tx;
static uint32_t s_dhcp_tx;
static bool s_rx_delivered;

static size_t put_u16be(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
    return 2u;
}

/* Build the canned victim->gateway UDP/53 DNS query for example.test. */
static void inject_rx(akn_net_attack_rx_frame_t *out)
{
    static const uint8_t k_gateway[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    static const uint8_t k_victim[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    static const char k_name[] = "example.test";
    uint8_t dns[64];
    memset(dns, 0, 12u);
    (void)put_u16be(&dns[0], 0x5151u);
    (void)put_u16be(&dns[2], 0x0100u); /* RD */
    (void)put_u16be(&dns[4], 1u);
    size_t o = 12u;
    dns[o++] = 7u;
    memcpy(&dns[o], k_name, 7u);
    o += 7u;
    dns[o++] = 4u;
    memcpy(&dns[o], "test", 4u);
    o += 4u;
    dns[o++] = 0u;
    o += put_u16be(&dns[o], 1u); /* A */
    o += put_u16be(&dns[o], 1u); /* IN */
    uint8_t udp[8 + 64];
    size_t ulen = net_ipudp_build(0xC0A80164u, 0xC0A80101u, 40000u, 53u, dns, o, udp, sizeof udp);
    if (ulen == 0u) {
        return;
    }
    uint8_t ip[20 + sizeof udp];
    size_t ilen = net_ipudp_ipv4_build(NET_IPUDP_PROTO_UDP, 0xC0A80164u, 0xC0A80101u, 64u, 0x5151u,
                                 udp, ulen, ip, sizeof ip);
    if (ilen == 0u) {
        return;
    }
    uint8_t frame[128];
    size_t n = net_l2_build_data(true, false, k_gateway, k_victim, k_gateway, 0u,
                                 NET_L2_ETHERTYPE_IPV4, ip, ilen, frame, sizeof frame);
    if (n == 0u) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->len = (uint16_t)n;
    out->wire_len = (uint16_t)n;
    out->rssi = -40;
    out->channel = s_channel;
    memcpy(out->data, frame, n);
}

static void classify_tx(const uint8_t *frame, size_t len)
{
    net_l2_data_t l2;
    if (!net_l2_parse_data(frame, len, &l2) || !l2.has_snap) {
        return;
    }
    if (l2.ethertype == NET_L2_ETHERTYPE_ARP) {
        s_arp_tx++;
        return;
    }
    if (l2.ethertype != NET_L2_ETHERTYPE_IPV4) {
        return;
    }
    net_ipudp_ipv4_t ip;
    if (!net_ipudp_ipv4_parse(l2.payload, l2.payload_len, &ip) || ip.proto != NET_IPUDP_PROTO_UDP) {
        return;
    }
    net_ipudp_udp_t udp;
    if (!net_ipudp_parse(ip.payload, ip.payload_len, ip.src, ip.dst, &udp)) {
        return;
    }
    if (udp.dport == 53u || udp.sport == 53u) {
        s_dns_tx++;
    } else if (udp.dport == 67u) {
        s_dhcp_tx++;
    }
}

akn_err_t akn_net_attack_open(uint8_t channel)
{
    if (channel < AKN_NET_ATTACK_CHANNEL_MIN || channel > AKN_NET_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        s_open = true;
        s_opens++;
        s_monitor = false;
        s_tx_ok = 0u;
        s_tx_err = 0u;
        s_rx_count = 0u;
        s_arp_tx = 0u;
        s_dns_tx = 0u;
        s_dhcp_tx = 0u;
        s_rx_delivered = false;
    }
    s_channel = channel;
    printf("emu-arp: open ch=%u\n", (unsigned)channel);
    return AKN_OK;
}

void akn_net_attack_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
    s_monitor = false;
    s_channel = 0u;
    printf("emu-arp: close opens=%lu closes=%lu tx=%lu err=%lu arp=%lu dns=%lu dhcp=%lu\n",
           (unsigned long)s_opens, (unsigned long)s_closes, (unsigned long)s_tx_ok,
           (unsigned long)s_tx_err, (unsigned long)s_arp_tx, (unsigned long)s_dns_tx,
           (unsigned long)s_dhcp_tx);
}

akn_err_t akn_net_attack_set_channel(uint8_t channel)
{
    if (channel < AKN_NET_ATTACK_CHANNEL_MIN || channel > AKN_NET_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    s_channel = channel;
    return AKN_OK;
}

akn_err_t akn_net_attack_tx(const uint8_t *frame, size_t len)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > AKN_NET_ATTACK_RX_FRAME_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    s_tx_ok++;
    classify_tx(frame, len);
    return AKN_OK;
}

akn_err_t akn_net_attack_monitor(int enable)
{
    if (enable) {
        if (!s_open) {
            return AKN_ERR_STATE;
        }
        s_monitor = true;
        printf("emu-arp: monitor on\n");
    } else {
        s_monitor = false;
    }
    return AKN_OK;
}

bool akn_net_attack_rx_poll(akn_net_attack_rx_frame_t *out)
{
    if (out == NULL || !s_open || !s_monitor || s_rx_delivered) {
        return false;
    }
    inject_rx(out);
    s_rx_delivered = true;
    s_rx_count++;
    return true;
}

void akn_net_attack_port_stats(akn_net_attack_port_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->open = s_open;
    out->monitor = s_monitor;
    out->channel = s_channel;
    out->tx_ok = s_tx_ok;
    out->tx_err = s_tx_err;
    out->rx_count = s_rx_count;
}
