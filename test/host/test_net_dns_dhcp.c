/*
 * test_net_dns_dhcp.c — host tests for the pure IPv4/UDP, DNS spoof and
 * DHCP starvation cores (TASKS.md AKN-0023, ADR-0072): byte vectors,
 * checksums, query parsing/building, rules, controller/ARP integration,
 * DHCPDISCOVER fields, MAC uniqueness/rate/duration/stop bounds.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "akn_err.h"
#include "net_arp.h"
#include "net_dhcp_flood.h"
#include "net_dns_spoof.h"
#include "net_ip_udp.h"
#include "net_l2.h"
#include "unity.h"

#define MAX_FRAMES 64
#define FRAME_CAP  512

typedef struct {
    uint8_t data[MAX_FRAMES][FRAME_CAP];
    size_t len[MAX_FRAMES];
    size_t count;
    int fail_at; /* 1-based tx call number that fails once; 0 = never */
} collector_t;

static akn_err_t collect_tx(void *ctx, const uint8_t *frame, size_t len)
{
    collector_t *c = (collector_t *)ctx;
    if (c->fail_at > 0 && (int)c->count + 1 == c->fail_at) {
        c->fail_at = 0;
        return AKN_ERR_IO;
    }
    if (c->count < MAX_FRAMES && len <= FRAME_CAP) {
        memcpy(c->data[c->count], frame, len);
        c->len[c->count] = len;
        c->count++;
    }
    return AKN_OK;
}

static const uint8_t k_victim_mac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
static const uint8_t k_gateway_mac[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_attacker_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};

static net_arp_cfg_t arp_cfg(net_arp_mode_t mode)
{
    net_arp_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.mode = mode;
    memcpy(cfg.victim_mac, k_victim_mac, 6);
    memcpy(cfg.gateway_mac, k_gateway_mac, 6);
    memcpy(cfg.attacker_mac, k_attacker_mac, 6);
    cfg.victim_ip = 0xC0A80164u;
    cfg.gateway_ip = 0xC0A80101u;
    cfg.channel = 6u;
    cfg.interval_ms = 1000u;
    cfg.duration_ms = 10000u;
    return cfg;
}

static void put_u16be(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
}

static uint16_t rd_u16be(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t rd_u32be(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* Build one DNS query message (header, one uncompressed question). */
static size_t build_dns_query(uint16_t id, bool rd, const char *name, uint16_t qtype,
                              uint16_t qclass, uint8_t *out, size_t cap)
{
    if (cap < 12u) {
        return 0u;
    }
    memset(out, 0, 12u);
    put_u16be(&out[0], id);
    put_u16be(&out[2], rd ? 0x0100u : 0u);
    put_u16be(&out[4], 1u);
    size_t o = 12u;
    const char *p = name;
    while (*p != '\0') {
        const char *dot = strchr(p, '.');
        size_t l = dot != NULL ? (size_t)(dot - p) : strlen(p);
        if (l == 0u || l > 63u || o + 1u + l + 4u > cap) {
            return 0u;
        }
        out[o++] = (uint8_t)l;
        memcpy(&out[o], p, l);
        o += l;
        if (dot == NULL) {
            break;
        }
        p = dot + 1;
    }
    if (o + 1u + 4u > cap) {
        return 0u;
    }
    out[o++] = 0u;
    put_u16be(&out[o], qtype);
    o += 2u;
    put_u16be(&out[o], qclass);
    o += 2u;
    return o;
}

/* Build a complete victim->gateway ToDS frame carrying UDP/53 + a DNS query. */
static size_t build_query_frame(const char *name, uint16_t id, uint16_t sport, bool rd,
                                uint8_t *out, size_t cap)
{
    uint8_t dns[512];
    size_t dlen = build_dns_query(id, rd, name, 1u, 1u, dns, sizeof dns);
    if (dlen == 0u) {
        return 0u;
    }
    uint8_t udp[8 + 512];
    size_t ulen = net_ipudp_build(0xC0A80164u, 0xC0A80101u, sport, 53u, dns, dlen, udp, sizeof udp);
    if (ulen == 0u) {
        return 0u;
    }
    uint8_t ip[20 + sizeof udp];
    size_t ilen = net_ipudp_ipv4_build(NET_IPUDP_PROTO_UDP, 0xC0A80164u, 0xC0A80101u, 64u, 0x1111u, udp,
                                 ulen, ip, sizeof ip);
    if (ilen == 0u) {
        return 0u;
    }
    return net_l2_build_data(true, false, k_gateway_mac, k_victim_mac, k_gateway_mac, 0x0022u,
                             NET_L2_ETHERTYPE_IPV4, ip, ilen, out, cap);
}

void setUp(void)
{}
void tearDown(void)
{}

/* ---- IPv4 / UDP -------------------------------------------------------------------------- */

static void test_ipv4_build_parse_and_checksum_vector(void)
{
    uint8_t payload[40];
    for (size_t i = 0u; i < sizeof payload; i++) {
        payload[i] = (uint8_t)(i + 1u);
    }
    uint8_t pkt[64];
    size_t n = net_ipudp_ipv4_build(NET_IPUDP_PROTO_UDP, 0xAC100A63u, 0xAC100A0Cu, 64u, 0x1C46u, payload,
                              sizeof payload, pkt, sizeof pkt);
    TEST_ASSERT_EQUAL_size_t(60, n);
    TEST_ASSERT_EQUAL_UINT8(0x45, pkt[0]);
    TEST_ASSERT_EQUAL_UINT16(60, rd_u16be(&pkt[2]));
    TEST_ASSERT_EQUAL_UINT16(0x1C46, rd_u16be(&pkt[4]));
    TEST_ASSERT_EQUAL_UINT8(64, pkt[8]);
    TEST_ASSERT_EQUAL_UINT8(17, pkt[9]);
    /* Header checksum computed over the 20-octet header (flags 0). */
    TEST_ASSERT_EQUAL_UINT16(0xF1DB, rd_u16be(&pkt[10]));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, &pkt[20], sizeof payload);

    net_ipudp_ipv4_t ip;
    TEST_ASSERT_TRUE(net_ipudp_ipv4_parse(pkt, n, &ip));
    TEST_ASSERT_EQUAL_UINT8(20, ip.ihl_bytes);
    TEST_ASSERT_EQUAL_UINT8(64, ip.ttl);
    TEST_ASSERT_EQUAL_UINT8(17, ip.proto);
    TEST_ASSERT_EQUAL_HEX32(0xAC100A63u, ip.src);
    TEST_ASSERT_EQUAL_HEX32(0xAC100A0Cu, ip.dst);
    TEST_ASSERT_EQUAL_size_t(40, ip.payload_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, ip.payload, sizeof payload);

    /* Bad checksum, wrong version, truncated total length and short buffer. */
    pkt[10] ^= 0x01u;
    TEST_ASSERT_FALSE(net_ipudp_ipv4_parse(pkt, n, &ip));
    pkt[10] ^= 0x01u;
    pkt[0] = 0x65u;
    TEST_ASSERT_FALSE(net_ipudp_ipv4_parse(pkt, n, &ip));
    pkt[0] = 0x45u;
    TEST_ASSERT_FALSE(net_ipudp_ipv4_parse(pkt, 30u, &ip));
    TEST_ASSERT_EQUAL_size_t(0, net_ipudp_ipv4_build(17u, 1u, 2u, 64u, 0u, payload, 40u, pkt, 50u));
    TEST_ASSERT_FALSE(net_ipudp_ipv4_parse(NULL, 20u, &ip));
    TEST_ASSERT_EQUAL_UINT16(0, net_ipudp_ipv4_checksum(NULL, 0u));
}

static void test_udp_build_parse_checksum_and_zero(void)
{
    const uint8_t payload[5] = {0xDE, 0xAD, 0xBE, 0xEF, 0x7Au};
    uint8_t udp[32];
    size_t n = net_ipudp_build(0xC0A80101u, 0xC0A80164u, 53u, 40000u, payload, sizeof payload, udp,
                             sizeof udp);
    TEST_ASSERT_EQUAL_size_t(13, n);
    TEST_ASSERT_EQUAL_UINT16(53, rd_u16be(&udp[0]));
    TEST_ASSERT_EQUAL_UINT16(40000, rd_u16be(&udp[2]));
    TEST_ASSERT_EQUAL_UINT16(13, rd_u16be(&udp[4]));
    TEST_ASSERT_NOT_EQUAL(0, rd_u16be(&udp[6]));

    net_ipudp_udp_t u;
    TEST_ASSERT_TRUE(net_ipudp_parse(udp, n, 0xC0A80101u, 0xC0A80164u, &u));
    TEST_ASSERT_EQUAL_UINT16(53, u.sport);
    TEST_ASSERT_EQUAL_UINT16(40000, u.dport);
    TEST_ASSERT_EQUAL_size_t(5, u.payload_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, u.payload, sizeof payload);

    /* Corrupt checksum is refused; an all-zero checksum (not computed) is accepted. */
    uint16_t saved = rd_u16be(&udp[6]);
    udp[6] ^= 0x01u;
    TEST_ASSERT_FALSE(net_ipudp_parse(udp, n, 0xC0A80101u, 0xC0A80164u, &u));
    udp[6] = 0u;
    udp[7] = 0u;
    TEST_ASSERT_TRUE(net_ipudp_parse(udp, n, 0xC0A80101u, 0xC0A80164u, &u));
    put_u16be(&udp[6], saved);
    /* Wrong pseudo-header / truncated / short buffer. */
    TEST_ASSERT_FALSE(net_ipudp_parse(udp, n, 0xC0A80102u, 0xC0A80164u, &u));
    TEST_ASSERT_FALSE(net_ipudp_parse(udp, 7u, 0xC0A80101u, 0xC0A80164u, &u));
    TEST_ASSERT_EQUAL_size_t(0, net_ipudp_build(1u, 2u, 1u, 2u, payload, 5u, udp, 10u));
    TEST_ASSERT_FALSE(net_ipudp_parse(NULL, 8u, 0u, 0u, &u));
}

/* ---- DNS spoof core ---------------------------------------------------------------------- */

static void test_dns_rules_parse_and_lookup(void)
{
    net_dns_spoof_rules_t rules;
    net_dns_spoof_rules_init(&rules);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_rules_parse(
                                      &rules, " Example.TEST = 192.168.1.50 ;\n"
                                              "b.test=10.0.0.2\n"));
    TEST_ASSERT_EQUAL_size_t(2, rules.count);
    TEST_ASSERT_EQUAL_STRING("example.test", rules.rules[0].domain);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80132u, rules.rules[0].ip);
    uint32_t ip = 0u;
    TEST_ASSERT_TRUE(net_dns_spoof_lookup(&rules, "ExAmPlE.tEsT", &ip));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80132u, ip);
    TEST_ASSERT_FALSE(net_dns_spoof_lookup(&rules, "www.example.test", &ip)); /* exact only */
    TEST_ASSERT_FALSE(net_dns_spoof_lookup(&rules, "example.test.", &ip));

    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          net_dns_spoof_rule_add(&rules, "example.test", 1u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          net_dns_spoof_rules_parse(&rules, "bad=1.2.3"));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          net_dns_spoof_rules_parse(&rules, "bad..test=1.2.3.4"));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dns_spoof_rules_parse(&rules, ""));
    /* The failed parses left the ruleset intact. */
    TEST_ASSERT_EQUAL_size_t(2, rules.count);

    net_dns_spoof_rules_t big;
    net_dns_spoof_rules_init(&big);
    for (int i = 0; i < 8; i++) {
        char name[32];
        snprintf(name, sizeof name, "r%d.test", i);
        TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_rule_add(&big, name, 0x0A000001u + (uint32_t)i));
    }
    TEST_ASSERT_EQUAL_INT(AKN_ERR_NO_MEM, net_dns_spoof_rule_add(&big, "r8.test", 1u));
}

static void test_dns_query_parse_and_rejections(void)
{
    uint8_t q[128];
    size_t qn = build_dns_query(0x1234u, true, "ExAmPlE.test", 1u, 1u, q, sizeof q);
    TEST_ASSERT_TRUE(qn > 12u);
    net_dns_query_t out;
    TEST_ASSERT_TRUE(net_dns_spoof_parse_query(q, qn, &out));
    TEST_ASSERT_EQUAL_UINT16(0x1234, out.id);
    TEST_ASSERT_TRUE(out.rd);
    TEST_ASSERT_EQUAL_UINT16(1, out.qtype);
    TEST_ASSERT_EQUAL_UINT16(1, out.qclass);
    TEST_ASSERT_EQUAL_STRING("example.test", out.qname);
    TEST_ASSERT_EQUAL_size_t(qn, out.question_end);
    TEST_ASSERT_EQUAL_UINT16(0, out.udp_sport);

    TEST_ASSERT_FALSE(net_dns_spoof_parse_query(q, 11u, &out));
    TEST_ASSERT_FALSE(net_dns_spoof_parse_query(NULL, qn, &out));
    /* Response and opcode != 0 are refused. */
    uint8_t bad[128];
    memcpy(bad, q, qn);
    put_u16be(&bad[2], 0x0100u | 0x8000u);
    TEST_ASSERT_FALSE(net_dns_spoof_parse_query(bad, qn, &out));
    memcpy(bad, q, qn);
    put_u16be(&bad[2], 0x0100u | 0x0800u);
    TEST_ASSERT_FALSE(net_dns_spoof_parse_query(bad, qn, &out));
    /* QDCOUNT must be 1. */
    memcpy(bad, q, qn);
    put_u16be(&bad[4], 2u);
    TEST_ASSERT_FALSE(net_dns_spoof_parse_query(bad, qn, &out));
    /* Compression pointer / reserved label bits in the question are refused. */
    memcpy(bad, q, qn);
    bad[12] = 0xC0u;
    TEST_ASSERT_FALSE(net_dns_spoof_parse_query(bad, qn, &out));
    memcpy(bad, q, qn);
    bad[12] = 0x40u;
    TEST_ASSERT_FALSE(net_dns_spoof_parse_query(bad, qn, &out));
    /* Truncated question. */
    TEST_ASSERT_FALSE(net_dns_spoof_parse_query(q, qn - 1u, &out));
}

static void test_dns_response_vector_fields(void)
{
    net_dns_spoof_rules_t rules;
    net_dns_spoof_rules_init(&rules);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_rule_add(&rules, "example.test", 0xC0A80132u));

    uint8_t q[128];
    size_t qn = build_dns_query(0x4B2Au, true, "example.test", 1u, 1u, q, sizeof q);
    uint8_t resp[512];
    size_t rn = 0u;
    bool answered = false;
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_answer(&rules, q, qn, resp, sizeof resp, &rn,
                                                        &answered));
    TEST_ASSERT_TRUE(answered);
    TEST_ASSERT_EQUAL_size_t(qn + 16u, rn);
    TEST_ASSERT_EQUAL_UINT16(0x4B2Au, rd_u16be(&resp[0]));
    TEST_ASSERT_EQUAL_UINT16(0x8500u, rd_u16be(&resp[2])); /* QR|AA|RD, RA=0, RCODE=0 */
    TEST_ASSERT_EQUAL_UINT16(1, rd_u16be(&resp[4]));
    TEST_ASSERT_EQUAL_UINT16(1, rd_u16be(&resp[6]));
    TEST_ASSERT_EQUAL_UINT16(0, rd_u16be(&resp[8]));
    TEST_ASSERT_EQUAL_UINT16(0, rd_u16be(&resp[10]));
    /* The question section is copied verbatim. */
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&q[12], &resp[12], qn - 12u);
    size_t a = qn;
    TEST_ASSERT_EQUAL_UINT8(0xC0, resp[a]);
    TEST_ASSERT_EQUAL_UINT8(0x0C, resp[a + 1u]);
    TEST_ASSERT_EQUAL_UINT16(1, rd_u16be(&resp[a + 2u]));
    TEST_ASSERT_EQUAL_UINT16(1, rd_u16be(&resp[a + 4u]));
    TEST_ASSERT_EQUAL_UINT32(60, rd_u32be(&resp[a + 6u]));
    TEST_ASSERT_EQUAL_UINT16(4, rd_u16be(&resp[a + 10u]));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80132u, rd_u32be(&resp[a + 12u]));

    /* RD=0 query copies RD=0 (QR|AA only). */
    qn = build_dns_query(0x0001u, false, "EXAMPLE.TEST", 1u, 1u, q, sizeof q);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_answer(&rules, q, qn, resp, sizeof resp, &rn,
                                                        &answered));
    TEST_ASSERT_TRUE(answered);
    TEST_ASSERT_EQUAL_UINT16(0x8400u, rd_u16be(&resp[2]));
    /* Question bytes stay exactly as sent (case preserved). */
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&q[12], &resp[12], qn - 12u);

    /* Unmatched, suffix, non-A and non-IN produce no answer. */
    qn = build_dns_query(0x0002u, true, "www.example.test", 1u, 1u, q, sizeof q);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_answer(&rules, q, qn, resp, sizeof resp, &rn,
                                                        &answered));
    TEST_ASSERT_FALSE(answered);
    TEST_ASSERT_EQUAL_size_t(0, rn);
    qn = build_dns_query(0x0003u, true, "example.test", 28u, 1u, q, sizeof q);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_answer(&rules, q, qn, resp, sizeof resp, &rn,
                                                        &answered));
    TEST_ASSERT_FALSE(answered);
    qn = build_dns_query(0x0004u, true, "example.test", 1u, 3u, q, sizeof q);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_answer(&rules, q, qn, resp, sizeof resp, &rn,
                                                        &answered));
    TEST_ASSERT_FALSE(answered);
    /* Too-small buffer and bad input. */
    qn = build_dns_query(0x0005u, true, "example.test", 1u, 1u, q, sizeof q);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          net_dns_spoof_answer(&rules, q, qn, resp, qn + 15u, &rn, &answered));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          net_dns_spoof_answer(NULL, q, qn, resp, sizeof resp, &rn, &answered));
}

static void test_dns_frame_parse_and_controller(void)
{
    uint8_t frame[256];
    size_t n = build_query_frame("example.test", 0x7777u, 40001u, true, frame, sizeof frame);
    TEST_ASSERT_TRUE(n > 0u);
    net_dns_query_t q;
    TEST_ASSERT_TRUE(net_dns_spoof_parse_frame(frame, n, k_victim_mac, k_gateway_mac, &q));
    TEST_ASSERT_EQUAL_UINT16(0x7777, q.id);
    TEST_ASSERT_EQUAL_UINT16(40001, q.udp_sport);
    TEST_ASSERT_EQUAL_STRING("example.test", q.qname);
    /* Wrong MACs and wrong port are rejected. */
    TEST_ASSERT_FALSE(net_dns_spoof_parse_frame(frame, n, k_gateway_mac, k_victim_mac, &q));
    TEST_ASSERT_FALSE(net_dns_spoof_parse_frame(frame, n, k_victim_mac, k_attacker_mac, &q));

    net_dns_spoof_rules_t rules;
    net_dns_spoof_rules_init(&rules);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_spoof_rule_add(&rules, "example.test", 0xC0A80132u));

    net_dns_ctrl_t c;
    net_dns_ctrl_init(&c);
    net_arp_cfg_t cfg = arp_cfg(NET_ARP_MODE_FORWARD);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dns_ctrl_confirm(&c, NULL, &rules));
    cfg.mode = NET_ARP_MODE_POISON_ONLY;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dns_ctrl_confirm(&c, &cfg, &rules));
    cfg.mode = NET_ARP_MODE_FORWARD;
    net_dns_spoof_rules_t empty;
    net_dns_spoof_rules_init(&empty);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dns_ctrl_confirm(&c, &cfg, &empty));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_ctrl_confirm(&c, &cfg, &rules));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, net_dns_ctrl_confirm(&c, &cfg, &rules));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, net_dns_ctrl_rx(&c, frame, n, collect_tx, NULL));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_ctrl_start(&c, 1000000u));

    collector_t col;
    memset(&col, 0, sizeof col);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_ctrl_tick(&c, 1000000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(2, col.count); /* poison pair */

    /* Matching query: spoofed answer to the victim, not forwarded. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_ctrl_rx(&c, frame, n, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(3, col.count);
    TEST_ASSERT_EQUAL_UINT32(1, c.dns_queries);
    TEST_ASSERT_EQUAL_UINT32(1, c.dns_answers);
    TEST_ASSERT_EQUAL_UINT32(1, c.arp.rx_frames);
    TEST_ASSERT_EQUAL_UINT32(0, c.arp.forwarded);
    uint8_t out[FRAME_CAP];
    size_t on = col.len[2];
    memcpy(out, col.data[2], on);
    net_l2_data_t d;
    TEST_ASSERT_TRUE(net_l2_parse_data(out, on, &d));
    TEST_ASSERT_TRUE(d.from_ds);
    TEST_ASSERT_FALSE(d.to_ds);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_victim_mac, d.addr1, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_gateway_mac, d.addr2, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_gateway_mac, d.addr3, 6);
    TEST_ASSERT_EQUAL_UINT16(NET_L2_ETHERTYPE_IPV4, d.ethertype);
    net_ipudp_ipv4_t ip;
    TEST_ASSERT_TRUE(net_ipudp_ipv4_parse(d.payload, d.payload_len, &ip));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, ip.src);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80164u, ip.dst);
    net_ipudp_udp_t udp;
    TEST_ASSERT_TRUE(net_ipudp_parse(ip.payload, ip.payload_len, ip.src, ip.dst, &udp));
    TEST_ASSERT_EQUAL_UINT16(53, udp.sport);
    TEST_ASSERT_EQUAL_UINT16(40001, udp.dport);
    net_dns_query_t rq;
    TEST_ASSERT_TRUE(net_dns_spoof_parse_query(udp.payload, udp.payload_len, &rq) == false);
    TEST_ASSERT_EQUAL_UINT16(0x7777, rd_u16be(udp.payload));
    TEST_ASSERT_EQUAL_UINT16(0x8500u, rd_u16be(&udp.payload[2]));
    TEST_ASSERT_EQUAL_UINT16(1, rd_u16be(&udp.payload[6]));
    size_t q_end = build_dns_query(0x7777u, true, "example.test", 1u, 1u, out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(q_end + 16u, udp.payload_len);
    TEST_ASSERT_EQUAL_UINT32(60, rd_u32be(&udp.payload[q_end + 6u]));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80132u, rd_u32be(&udp.payload[q_end + 12u]));

    /* Unmatched query is forwarded, no answer and no DNS answer counter. */
    uint8_t other[256];
    size_t on2 = build_query_frame("other.test", 0x8888u, 40002u, true, other, sizeof other);
    TEST_ASSERT_TRUE(on2 > 0u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dns_ctrl_rx(&c, other, on2, collect_tx, &col));
    TEST_ASSERT_EQUAL_UINT32(2, c.dns_queries);
    TEST_ASSERT_EQUAL_UINT32(1, c.dns_answers);
    TEST_ASSERT_EQUAL_UINT32(2, c.arp.rx_frames);
    TEST_ASSERT_EQUAL_UINT32(1, c.arp.forwarded);
    TEST_ASSERT_EQUAL_UINT16(0x8888u, rd_u16be(&col.data[3][32u + 20u + 8u])); /* forwarded */

    /* TX failure on a spoofed answer counts dns_errors and reports the error. */
    uint8_t again[256];
    size_t an = build_query_frame("example.test", 0x9999u, 40003u, true, again, sizeof again);
    TEST_ASSERT_TRUE(an > 0u);
    col.fail_at = (int)col.count + 1;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, net_dns_ctrl_rx(&c, again, an, collect_tx, &col));
    TEST_ASSERT_EQUAL_UINT32(1, c.dns_errors);
    TEST_ASSERT_EQUAL_UINT32(1, c.dns_answers);

    /* Stop restores the ARP mappings (6 frames) and refuses further RX. */
    size_t before = col.count;
    TEST_ASSERT_TRUE(net_dns_ctrl_stop_user(&c, 1500000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(before + 6u, col.count);
    TEST_ASSERT_EQUAL_INT(NET_ARP_STATE_STOPPED, c.arp.state);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, net_dns_ctrl_rx(&c, frame, n, collect_tx, &col));
}

/* ---- DHCP starvation core ---------------------------------------------------------------- */

static void test_dhcp_discover_fields_and_frame(void)
{
    const uint8_t mac[6] = {0x02, 0x11, 0x22, 0x33, 0x44, 0x55};
    net_dhcp_discover_t d;
    memset(&d, 0, sizeof d);
    memcpy(d.mac, mac, 6);
    d.xid = 0xDEADBEEFu;
    d.secs = 3u;
    d.flags = NET_DHCP_FLAG_BROADCAST;
    d.requested_ip = 0xC0A80132u;
    d.hostname = "lab";
    d.vendor = "akn";
    uint8_t pkt[NET_DHCP_MAX_MSG];
    size_t n = net_dhcp_build_discover(&d, pkt, sizeof pkt);
    TEST_ASSERT_TRUE(n >= NET_DHCP_MIN_LEN && n <= NET_DHCP_MAX_MSG);
    TEST_ASSERT_EQUAL_UINT8(1, pkt[0]);   /* op BOOTREQUEST */
    TEST_ASSERT_EQUAL_UINT8(1, pkt[1]);   /* htype Ethernet */
    TEST_ASSERT_EQUAL_UINT8(6, pkt[2]);   /* hlen */
    TEST_ASSERT_EQUAL_UINT8(0, pkt[3]);   /* hops */
    TEST_ASSERT_EQUAL_UINT32(0xDEADBEEFu, rd_u32be(&pkt[4]));
    TEST_ASSERT_EQUAL_UINT16(3, rd_u16be(&pkt[8]));
    TEST_ASSERT_EQUAL_UINT16(0x8000, rd_u16be(&pkt[10]));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, &pkt[28], 6);
    for (size_t i = 34u; i < 236u; i++) {
        TEST_ASSERT_EQUAL_UINT8(0, pkt[i]);
    }
    TEST_ASSERT_EQUAL_UINT8(0x63, pkt[236]);
    TEST_ASSERT_EQUAL_UINT8(0x82, pkt[237]);
    TEST_ASSERT_EQUAL_UINT8(0x53, pkt[238]);
    TEST_ASSERT_EQUAL_UINT8(0x63, pkt[239]);
    TEST_ASSERT_EQUAL_UINT8(53, pkt[240]);
    TEST_ASSERT_EQUAL_UINT8(1, pkt[241]);
    TEST_ASSERT_EQUAL_UINT8(1, pkt[242]); /* DISCOVER */
    TEST_ASSERT_EQUAL_UINT8(55, pkt[243]);
    TEST_ASSERT_EQUAL_UINT8(9, pkt[244]);
    TEST_ASSERT_EQUAL_UINT8(1, pkt[245]);
    TEST_ASSERT_EQUAL_UINT8(3, pkt[246]);
    TEST_ASSERT_EQUAL_UINT8(6, pkt[247]);
    TEST_ASSERT_EQUAL_UINT8(15, pkt[248]);
    TEST_ASSERT_EQUAL_UINT8(26, pkt[249]);
    TEST_ASSERT_EQUAL_UINT8(28, pkt[250]);
    TEST_ASSERT_EQUAL_UINT8(51, pkt[251]);
    TEST_ASSERT_EQUAL_UINT8(58, pkt[252]);
    TEST_ASSERT_EQUAL_UINT8(59, pkt[253]);
    TEST_ASSERT_EQUAL_UINT8(12, pkt[254]);
    TEST_ASSERT_EQUAL_UINT8(3, pkt[255]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY("lab", &pkt[256], 3);
    TEST_ASSERT_EQUAL_UINT8(60, pkt[259]);
    TEST_ASSERT_EQUAL_UINT8(3, pkt[260]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY("akn", &pkt[261], 3);
    TEST_ASSERT_EQUAL_UINT8(50, pkt[264]);
    TEST_ASSERT_EQUAL_UINT8(4, pkt[265]);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80132u, rd_u32be(&pkt[266]));
    TEST_ASSERT_EQUAL_UINT8(255, pkt[270]);

    /* Minimal discover pads to 300 and omits optional options. */
    memset(&d, 0, sizeof d);
    memcpy(d.mac, mac, 6);
    d.xid = 1u;
    d.flags = NET_DHCP_FLAG_BROADCAST;
    TEST_ASSERT_EQUAL_size_t(300, net_dhcp_build_discover(&d, pkt, sizeof pkt));
    TEST_ASSERT_EQUAL_UINT8(255, pkt[254]);
    TEST_ASSERT_EQUAL_UINT8(0, pkt[255]); /* zero padding */
    TEST_ASSERT_EQUAL_size_t(0, net_dhcp_build_discover(&d, pkt, 299u));
    d.hostname = "01234567890123456789012345678901234567890123456789012345678901234"; /* 65 */
    TEST_ASSERT_EQUAL_size_t(0, net_dhcp_build_discover(&d, pkt, sizeof pkt));

    /* Full broadcast frame: 802.11 broadcast + LLC/SNAP + IP + UDP + DHCP. */
    uint8_t frame[NET_DHCP_FRAME_MAX];
    size_t fn = net_dhcp_build_frame(mac, 0x11223344u, 0u, 0u, NULL, NULL, frame, sizeof frame);
    TEST_ASSERT_EQUAL_size_t(24u + 8u + 20u + 8u + 300u, fn);
    static const uint8_t bcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    net_l2_data_t l2;
    TEST_ASSERT_TRUE(net_l2_parse_data(frame, fn, &l2));
    TEST_ASSERT_FALSE(l2.to_ds);
    TEST_ASSERT_FALSE(l2.from_ds);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(bcast, l2.addr1, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, l2.addr2, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(bcast, l2.addr3, 6);
    TEST_ASSERT_EQUAL_UINT16(NET_L2_ETHERTYPE_IPV4, l2.ethertype);
    net_ipudp_ipv4_t ip;
    TEST_ASSERT_TRUE(net_ipudp_ipv4_parse(l2.payload, l2.payload_len, &ip));
    TEST_ASSERT_EQUAL_HEX32(0u, ip.src);
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, ip.dst);
    TEST_ASSERT_EQUAL_UINT8(17, ip.proto);
    net_ipudp_udp_t udp;
    TEST_ASSERT_TRUE(net_ipudp_parse(ip.payload, ip.payload_len, ip.src, ip.dst, &udp));
    TEST_ASSERT_EQUAL_UINT16(68, udp.sport);
    TEST_ASSERT_EQUAL_UINT16(67, udp.dport);
    TEST_ASSERT_EQUAL_size_t(300, udp.payload_len);
    TEST_ASSERT_EQUAL_UINT8(1, udp.payload[0]);
    TEST_ASSERT_EQUAL_UINT16(0x8000, rd_u16be(&udp.payload[10]));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, &udp.payload[28], 6);
    TEST_ASSERT_EQUAL_UINT8(0x63, udp.payload[236]);
    TEST_ASSERT_EQUAL_UINT8(1, udp.payload[242]);
}

static void test_dhcp_macgen_local_admin_and_uniqueness(void)
{
    net_dhcp_macgen_t a;
    net_dhcp_macgen_t b;
    net_dhcp_macgen_init(&a, 0x12345678u);
    net_dhcp_macgen_init(&b, 0x12345678u);
    uint8_t seen[200][6];
    for (size_t i = 0u; i < 200u; i++) {
        uint8_t mac[6];
        uint8_t mac_b[6];
        TEST_ASSERT_TRUE(net_dhcp_macgen_next(&a, mac));
        TEST_ASSERT_TRUE(net_dhcp_macgen_next(&b, mac_b));
        TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, mac_b, 6); /* deterministic for a seed */
        TEST_ASSERT_EQUAL_UINT8(0x02, mac[0] & 0x03u); /* unicast + locally administered */
        for (size_t j = 0u; j < i; j++) {
            TEST_ASSERT_TRUE(memcmp(seen[j], mac, 6) != 0);
        }
        memcpy(seen[i], mac, 6);
    }
    TEST_ASSERT_EQUAL_UINT32(200, a.generated);
    TEST_ASSERT_EQUAL_UINT8(0, net_dhcp_xorshift32(NULL));
    uint32_t s = 0u;
    TEST_ASSERT_TRUE(net_dhcp_xorshift32(&s) != 0u);
    TEST_ASSERT_FALSE(net_dhcp_macgen_next(NULL, seen[0]));
}

static void test_dhcp_controller_validation_rate_and_stop(void)
{
    net_dhcp_ctrl_t c;
    net_dhcp_ctrl_init(&c);
    TEST_ASSERT_EQUAL_STRING("idle", net_dhcp_state_str(c.state));
    net_dhcp_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.channel = 6u;
    cfg.rate_pps = 10u;
    cfg.burst_ms = 200u;
    cfg.duration_ms = 5000u;
    cfg.seed = 0xCAFEu;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(&c, NULL));
    net_dhcp_cfg_t bad = cfg;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.rate_pps = 4u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(&c, &bad));
    bad.rate_pps = 51u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.burst_ms = 99u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(&c, &bad));
    bad.burst_ms = 1001u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.duration_ms = 999u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(&c, &bad));
    bad.duration_ms = 60001u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_confirm(&c, &bad));

    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_STRING("confirmed", net_dhcp_state_str(c.state));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, net_dhcp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, net_dhcp_ctrl_tick(&c, 0u, collect_tx, NULL));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_start(&c, 1000000u));
    TEST_ASSERT_EQUAL_STRING("running", net_dhcp_state_str(c.state));

    collector_t col;
    memset(&col, 0, sizeof col);
    /* Burst at t=1.000 s: 10 pps * 200 ms = 2 frames. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_tick(&c, 1000000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(2, col.count);
    TEST_ASSERT_EQUAL_UINT32(2, c.sent);
    TEST_ASSERT_EQUAL_UINT32(2, c.unique_macs);
    TEST_ASSERT_EQUAL_UINT32(1, c.bursts);
    /* Before the next burst: nothing more; at 1.199 s still 2. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_tick(&c, 1199999u, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(2, col.count);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_tick(&c, 1200000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(4, col.count);
    /* Every frame: broadcast L2, addr2 == chaddr, local-admin unicast MAC, xid nonzero. */
    for (size_t i = 0u; i < col.count; i++) {
        net_l2_data_t l2;
        TEST_ASSERT_TRUE(net_l2_parse_data(col.data[i], col.len[i], &l2));
        TEST_ASSERT_FALSE(l2.to_ds);
        TEST_ASSERT_FALSE(l2.from_ds);
        TEST_ASSERT_EQUAL_UINT8(0xFF, l2.addr1[0]);
        TEST_ASSERT_EQUAL_UINT8(0x02, l2.addr2[0] & 0x03u);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(l2.addr2, &col.data[i][32u + 20u + 8u + 28u], 6);
        TEST_ASSERT_NOT_EQUAL(0, rd_u32be(&col.data[i][32u + 20u + 8u + 4u]));
    }
    /* Stop ends traffic immediately; ticks are refused and nothing is sent. */
    TEST_ASSERT_TRUE(net_dhcp_ctrl_stop_user(&c, 1500000u));
    TEST_ASSERT_EQUAL_STRING("stopped", net_dhcp_state_str(c.state));
    TEST_ASSERT_EQUAL_STRING("user", net_dhcp_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(500, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(4500, c.remaining_ms);
    size_t frozen = col.count;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, net_dhcp_ctrl_tick(&c, 1600000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(frozen, col.count);
    TEST_ASSERT_FALSE(net_dhcp_ctrl_stop_user(&c, 1600000u));
}

static void test_dhcp_rate_plan_fractional_and_limits(void)
{
    /* 5 pps with 200 ms bursts = 1 frame per burst. */
    net_dhcp_ctrl_t c;
    net_dhcp_ctrl_init(&c);
    net_dhcp_cfg_t cfg = {.channel = 1u,
                          .rate_pps = 5u,
                          .burst_ms = 200u,
                          .duration_ms = 2000u,
                          .seed = 77u};
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_start(&c, 0u));
    collector_t col;
    memset(&col, 0, sizeof col);
    for (uint64_t t = 0u; t < 1000000u; t += 200000u) {
        TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_tick(&c, t, collect_tx, &col));
    }
    TEST_ASSERT_EQUAL_size_t(5, col.count);
    TEST_ASSERT_EQUAL_UINT32(5, c.unique_macs);

    /* 7 pps with 100 ms bursts: fractional carry sends exactly 7 per second. */
    net_dhcp_ctrl_init(&c);
    cfg.rate_pps = 7u;
    cfg.burst_ms = 100u;
    cfg.duration_ms = 2000u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_start(&c, 0u));
    memset(&col, 0, sizeof col);
    for (uint64_t t = 0u; t < 1000000u; t += 100000u) {
        TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_tick(&c, t, collect_tx, &col));
    }
    TEST_ASSERT_EQUAL_size_t(7, col.count);

    /* Duration end stops with DONE and emits nothing further. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_tick(&c, 2000000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_STRING("stopped", net_dhcp_state_str(c.state));
    TEST_ASSERT_EQUAL_STRING("done", net_dhcp_stop_reason_str(c.stop_reason));
    size_t at_end = col.count;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, net_dhcp_ctrl_tick(&c, 3000000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(at_end, col.count);

    /* Tick late by more than the grace -> TIMEOUT. */
    net_dhcp_ctrl_init(&c);
    cfg.duration_ms = 1000u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_tick(&c, 2500000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_STRING("timeout", net_dhcp_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(0, c.sent); /* deadline checked before any burst */
    TEST_ASSERT_EQUAL_UINT32(1000, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0, c.remaining_ms);

    /* Tick before start and NULL tx are invalid. */
    net_dhcp_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_start(&c, 500000u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_tick(&c, 499999u, collect_tx, &col));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, net_dhcp_ctrl_tick(&c, 500000u, NULL, &col));
}

static void test_dhcp_tx_failure_and_confirmed_stop(void)
{
    net_dhcp_ctrl_t c;
    net_dhcp_ctrl_init(&c);
    net_dhcp_cfg_t cfg = {.channel = 6u,
                          .rate_pps = 50u,
                          .burst_ms = 100u,
                          .duration_ms = 5000u,
                          .seed = 1u};
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_TRUE(net_dhcp_ctrl_stop(&c, 0u, NET_DHCP_STOP_NONE));
    TEST_ASSERT_EQUAL_INT(NET_DHCP_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_STRING("none", net_dhcp_stop_reason_str(c.stop_reason));

    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, net_dhcp_ctrl_start(&c, 0u));
    collector_t col;
    memset(&col, 0, sizeof col);
    col.fail_at = 3;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, net_dhcp_ctrl_tick(&c, 0u, collect_tx, &col));
    TEST_ASSERT_EQUAL_STRING("stopped", net_dhcp_state_str(c.state));
    TEST_ASSERT_EQUAL_STRING("error", net_dhcp_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(2, c.sent);
    TEST_ASSERT_EQUAL_UINT32(1, c.errors);
    TEST_ASSERT_EQUAL_UINT32(2, c.unique_macs);
    size_t frozen = col.count;
    TEST_ASSERT_FALSE(net_dhcp_ctrl_stop_user(&c, 100000u));
    TEST_ASSERT_EQUAL_size_t(frozen, col.count);
    net_dhcp_ctrl_reset(&c);
    TEST_ASSERT_EQUAL_INT(NET_DHCP_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_UINT32(0, c.sent);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ipv4_build_parse_and_checksum_vector);
    RUN_TEST(test_udp_build_parse_checksum_and_zero);
    RUN_TEST(test_dns_rules_parse_and_lookup);
    RUN_TEST(test_dns_query_parse_and_rejections);
    RUN_TEST(test_dns_response_vector_fields);
    RUN_TEST(test_dns_frame_parse_and_controller);
    RUN_TEST(test_dhcp_discover_fields_and_frame);
    RUN_TEST(test_dhcp_macgen_local_admin_and_uniqueness);
    RUN_TEST(test_dhcp_controller_validation_rate_and_stop);
    RUN_TEST(test_dhcp_rate_plan_fractional_and_limits);
    RUN_TEST(test_dhcp_tx_failure_and_confirmed_stop);
    return UNITY_END();
}
