/*
 * test_net_attack.c — host tests for the pure raw-L2/ARP cores (TASKS.md
 * AKN-0022, ADR-0071): 802.11 data-frame builder/parser byte vectors and
 * QoS/HT/WDS offsets, ARP request/reply codec, poison rounds, restore
 * frames, forwarding rewrite, counters, bounds and state machine.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "akn_err.h"
#include "net_arp.h"
#include "net_l2.h"
#include "unity.h"

#define MAX_FRAMES 64
#define FRAME_CAP  256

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

static net_arp_cfg_t valid_cfg(void)
{
    net_arp_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.mode = NET_ARP_MODE_POISON_ONLY;
    const uint8_t victim[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    const uint8_t gateway[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    const uint8_t attacker[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
    memcpy(cfg.victim_mac, victim, 6);
    memcpy(cfg.gateway_mac, gateway, 6);
    memcpy(cfg.attacker_mac, attacker, 6);
    cfg.victim_ip = 0xC0A80164u;  /* 192.168.1.100 */
    cfg.gateway_ip = 0xC0A80101u; /* 192.168.1.1 */
    cfg.channel = 6u;
    cfg.interval_ms = 1000u;
    cfg.duration_ms = 5000u;
    return cfg;
}

/* Build a raw 802.11 data frame with explicit FC bytes, optional addr4,
 * QoS and HT bytes followed by LLC/SNAP + ethertype + payload. */
static size_t raw_frame(uint8_t fc0, uint8_t fc1, size_t extra_hdr, const uint8_t *snap_payload,
                        size_t snap_len, uint8_t *out, size_t cap)
{
    size_t total = 24u + extra_hdr + snap_len;
    if (cap < total) {
        return 0u;
    }
    memset(out, 0, 24u + extra_hdr);
    out[0] = fc0;
    out[1] = fc1;
    /* addr1 = 00:11:22:33:44:55, addr2 = AA:BB:CC:DD:EE:01, addr3 = 00:11:22:33:44:55 */
    const uint8_t a1[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    const uint8_t a2[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    memcpy(&out[4], a1, 6);
    memcpy(&out[10], a2, 6);
    memcpy(&out[16], a1, 6);
    if (extra_hdr >= 6u) {
        const uint8_t a4[6] = {0x02, 0, 0, 0, 0, 1};
        memcpy(&out[24], a4, 6);
    }
    out[22] = 0x23;
    out[23] = 0x01;
    memcpy(&out[24u + extra_hdr], snap_payload, snap_len);
    return total;
}

void setUp(void)
{}
void tearDown(void)
{}

static void test_l2_build_data_frame_vector(void)
{
    const uint8_t a1[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    const uint8_t a2[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    const uint8_t a3[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};
    const uint8_t payload[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    uint8_t out[64];
    size_t n = net_l2_build_data(true, false, a1, a2, a3, 0x1234u, NET_L2_ETHERTYPE_ARP, payload,
                                 sizeof payload, out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(36, n);
    TEST_ASSERT_EQUAL_UINT8(0x08, out[0]);
    TEST_ASSERT_EQUAL_UINT8(0x01, out[1]);
    TEST_ASSERT_EQUAL_UINT8(0x00, out[2]);
    TEST_ASSERT_EQUAL_UINT8(0x00, out[3]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a1, &out[4], 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a2, &out[10], 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a3, &out[16], 6);
    TEST_ASSERT_EQUAL_UINT8(0x34, out[22]);
    TEST_ASSERT_EQUAL_UINT8(0x12, out[23]);
    static const uint8_t k_snap[8] = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x08, 0x06};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_snap, &out[24], 8);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, &out[32], 4);

    /* FromDS flag. */
    n = net_l2_build_data(false, true, a1, a2, a3, 0u, NET_L2_ETHERTYPE_IPV4, payload,
                          sizeof payload, out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(36, n);
    TEST_ASSERT_EQUAL_UINT8(0x02, out[1]);
    TEST_ASSERT_EQUAL_UINT8(0x08, out[30]);
    TEST_ASSERT_EQUAL_UINT8(0x00, out[31]);

    /* Empty payload is valid; SNAP still present. */
    n = net_l2_build_data(false, false, a1, a2, a3, 0u, NET_L2_ETHERTYPE_ARP, NULL, 0u, out,
                          sizeof out);
    TEST_ASSERT_EQUAL_size_t(32, n);

    /* Bounds and bad arguments. */
    TEST_ASSERT_EQUAL_size_t(
        0, net_l2_build_data(true, false, a1, a2, a3, 0u, 0x0806u, payload, 4u, out, 35u));
    TEST_ASSERT_EQUAL_size_t(
        0, net_l2_build_data(true, true, a1, a2, a3, 0u, 0x0806u, payload, 4u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(
        0, net_l2_build_data(true, false, NULL, a2, a3, 0u, 0x0806u, payload, 4u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(
        0, net_l2_build_data(true, false, a1, a2, a3, 0u, 0x0806u, NULL, 4u, out, sizeof out));
    uint8_t big[NET_L2_MAX_PAYLOAD + 1u];
    memset(big, 0, sizeof big);
    TEST_ASSERT_EQUAL_size_t(0, net_l2_build_data(true, false, a1, a2, a3, 0u, 0x0806u, big,
                                                  sizeof big, out, sizeof out));
}

static void test_l2_parse_offsets_and_bounds(void)
{
    const uint8_t a1[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    const uint8_t a2[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    const uint8_t a3[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};
    const uint8_t payload[3] = {1u, 2u, 3u};
    uint8_t frame[128];
    size_t n = net_l2_build_data(true, false, a1, a2, a3, 0x0ABC, 0x0806u, payload, sizeof payload,
                                 frame, sizeof frame);
    net_l2_data_t d;
    TEST_ASSERT_TRUE(net_l2_parse_data(frame, n, &d));
    TEST_ASSERT_TRUE(d.to_ds);
    TEST_ASSERT_FALSE(d.from_ds);
    TEST_ASSERT_FALSE(d.qos);
    TEST_ASSERT_FALSE(d.htc);
    TEST_ASSERT_EQUAL_size_t(24, d.header_len);
    TEST_ASSERT_EQUAL_UINT16(0x0ABC, d.seq_ctrl);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a1, d.addr1, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a2, d.addr2, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a3, d.addr3, 6);
    TEST_ASSERT_NULL(d.addr4);
    TEST_ASSERT_TRUE(d.has_snap);
    TEST_ASSERT_EQUAL_HEX16(0x0806, d.ethertype);
    TEST_ASSERT_EQUAL_size_t(3, d.payload_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, d.payload, 3);

    /* QoS data: subtype 8, +2 octet QoS control. */
    uint8_t snap[8 + 3] = {0xAA, 0xAA, 0x03, 0x00, 0x00, 0x00, 0x08, 0x00, 9u, 8u, 7u};
    n = raw_frame(0x88, 0x01, 2u, snap, sizeof snap, frame, sizeof frame);
    TEST_ASSERT_TRUE(net_l2_parse_data(frame, n, &d));
    TEST_ASSERT_TRUE(d.qos);
    TEST_ASSERT_FALSE(d.htc);
    TEST_ASSERT_EQUAL_size_t(26, d.header_len);
    TEST_ASSERT_TRUE(d.has_snap);
    TEST_ASSERT_EQUAL_HEX16(0x0800, d.ethertype);
    TEST_ASSERT_EQUAL_size_t(3, d.payload_len);
    TEST_ASSERT_EQUAL_UINT8(9, d.payload[0]);

    /* WDS + QoS + HT control (Order bit): 24 + 6 + 2 + 4 = 36. */
    n = raw_frame(0x88, 0x03, 12u, snap, sizeof snap, frame, sizeof frame);
    TEST_ASSERT_TRUE(net_l2_parse_data(frame, n, &d));
    TEST_ASSERT_TRUE(d.to_ds);
    TEST_ASSERT_TRUE(d.from_ds);
    TEST_ASSERT_TRUE(d.qos);
    TEST_ASSERT_FALSE(d.htc); /* Order bit not set */
    TEST_ASSERT_EQUAL_size_t(32, d.header_len);
    TEST_ASSERT_NOT_NULL(d.addr4);
    TEST_ASSERT_EQUAL_UINT8(0x02, d.addr4[0]);

    n = raw_frame(0x88, 0x83, 12u, snap, sizeof snap, frame, sizeof frame);
    TEST_ASSERT_TRUE(net_l2_parse_data(frame, n, &d));
    TEST_ASSERT_TRUE(d.htc);
    TEST_ASSERT_EQUAL_size_t(36, d.header_len);
    TEST_ASSERT_EQUAL_UINT8(9, d.payload[0]);

    /* Non-data, protected, truncated, and plain frame without LLC. */
    n = raw_frame(0x80, 0x00, 0u, snap, sizeof snap, frame, sizeof frame);
    TEST_ASSERT_FALSE(net_l2_parse_data(frame, n, &d));
    n = raw_frame(0x08, 0x41, 0u, snap, sizeof snap, frame, sizeof frame);
    TEST_ASSERT_FALSE(net_l2_parse_data(frame, n, &d));
    TEST_ASSERT_FALSE(net_l2_parse_data(frame, 23u, &d));
    memset(frame, 0, 24);
    frame[0] = 0x08;
    TEST_ASSERT_TRUE(net_l2_parse_data(frame, 24u, &d));
    TEST_ASSERT_FALSE(d.has_snap);
    TEST_ASSERT_EQUAL_size_t(0, d.payload_len);
    TEST_ASSERT_FALSE(net_l2_parse_data(NULL, 24u, &d));
}

static void test_arp_build_parse_roundtrip(void)
{
    const uint8_t sha[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    const uint8_t tha[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    uint8_t pkt[NET_ARP_PKT_LEN];
    size_t n =
        net_arp_build(NET_ARP_OP_REQUEST, sha, 0xC0A80164u, tha, 0xC0A80101u, pkt, sizeof pkt);
    TEST_ASSERT_EQUAL_size_t(28, n);
    static const uint8_t k_head[8] = {0x00, 0x01, 0x08, 0x00, 0x06, 0x04, 0x00, 0x01};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_head, pkt, 8);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(sha, &pkt[8], 6);
    static const uint8_t k_spa[4] = {0xC0, 0xA8, 0x01, 0x64};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_spa, &pkt[14], 4);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tha, &pkt[18], 6);
    static const uint8_t k_tpa[4] = {0xC0, 0xA8, 0x01, 0x01};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_tpa, &pkt[24], 4);

    net_arp_msg_t m;
    TEST_ASSERT_TRUE(net_arp_parse(pkt, n, &m));
    TEST_ASSERT_EQUAL_UINT16(1, m.htype);
    TEST_ASSERT_EQUAL_HEX16(0x0800, m.ptype);
    TEST_ASSERT_EQUAL_UINT8(6, m.hlen);
    TEST_ASSERT_EQUAL_UINT8(4, m.plen);
    TEST_ASSERT_EQUAL_UINT16(NET_ARP_OP_REQUEST, m.op);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(sha, m.sha, 6);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80164u, m.spa);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(tha, m.tha, 6);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, m.tpa);

    n = net_arp_build(NET_ARP_OP_REPLY, tha, 0xC0A80101u, sha, 0xC0A80164u, pkt, sizeof pkt);
    TEST_ASSERT_EQUAL_size_t(28, n);
    TEST_ASSERT_TRUE(net_arp_parse(pkt, n, &m));
    TEST_ASSERT_EQUAL_UINT16(NET_ARP_OP_REPLY, m.op);

    TEST_ASSERT_EQUAL_size_t(0, net_arp_build(0u, sha, 1u, tha, 2u, pkt, sizeof pkt));
    TEST_ASSERT_EQUAL_size_t(0, net_arp_build(3u, sha, 1u, tha, 2u, pkt, sizeof pkt));
    TEST_ASSERT_EQUAL_size_t(0, net_arp_build(NET_ARP_OP_REQUEST, sha, 1u, tha, 2u, pkt, 27u));
    TEST_ASSERT_FALSE(net_arp_parse(pkt, 27u, &m));
    pkt[0] = 0x00;
    pkt[1] = 0x02; /* bad htype */
    TEST_ASSERT_FALSE(net_arp_parse(pkt, 28u, &m));
    pkt[0] = 0x00;
    pkt[1] = 0x01;
    pkt[6] = 0x00;
    pkt[7] = 0x03; /* bad op */
    TEST_ASSERT_FALSE(net_arp_parse(pkt, 28u, &m));

    uint32_t ip = 0u;
    TEST_ASSERT_TRUE(net_arp_ipv4_parse("192.168.1.100", &ip));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80164u, ip);
    TEST_ASSERT_FALSE(net_arp_ipv4_parse("192.168.1.256", &ip));
    TEST_ASSERT_FALSE(net_arp_ipv4_parse("192.168.1", &ip));
    TEST_ASSERT_FALSE(net_arp_ipv4_parse("1.2.3.4x", &ip));
    char ip_text[16];
    net_arp_ipv4_format(0xC0A80101u, ip_text, sizeof ip_text);
    TEST_ASSERT_EQUAL_STRING("192.168.1.1", ip_text);

    uint8_t mac[6];
    TEST_ASSERT_TRUE(net_arp_mac_parse("aa:bb:cc:dd:ee:01", mac));
    TEST_ASSERT_EQUAL_UINT8(0xAA, mac[0]);
    TEST_ASSERT_EQUAL_UINT8(0x01, mac[5]);
    TEST_ASSERT_FALSE(net_arp_mac_parse("aa:bb:cc:dd:ee", mac));
    TEST_ASSERT_FALSE(net_arp_mac_parse("gg:bb:cc:dd:ee:01", mac));
    char mac_text[18];
    net_arp_mac_format(mac, mac_text, sizeof mac_text);
    TEST_ASSERT_EQUAL_STRING("aa:bb:cc:dd:ee:01", mac_text);
}

static void test_arp_frame_extract_only_arp_ethertype(void)
{
    const uint8_t sha[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};
    const uint8_t tha[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    uint8_t arp[NET_ARP_PKT_LEN];
    TEST_ASSERT_EQUAL_size_t(
        28, net_arp_build(NET_ARP_OP_REPLY, sha, 0xC0A80101u, tha, 0xC0A80164u, arp, sizeof arp));
    uint8_t frame[64];
    size_t n = net_l2_build_data(false, true, tha, sha, sha, 0u, NET_L2_ETHERTYPE_ARP, arp,
                                 sizeof arp, frame, sizeof frame);
    net_arp_msg_t m;
    TEST_ASSERT_TRUE(net_arp_parse_frame(frame, n, &m));
    TEST_ASSERT_EQUAL_UINT16(NET_ARP_OP_REPLY, m.op);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, m.spa);

    /* IPv4 EtherType carrying ARP bytes must be refused. */
    n = net_l2_build_data(false, true, tha, sha, sha, 0u, NET_L2_ETHERTYPE_IPV4, arp, sizeof arp,
                          frame, sizeof frame);
    TEST_ASSERT_FALSE(net_arp_parse_frame(frame, n, &m));

    /* Protected data frame is refused. */
    n = net_l2_build_data(false, true, tha, sha, sha, 0u, NET_L2_ETHERTYPE_ARP, arp, sizeof arp,
                          frame, sizeof frame);
    frame[1] |= NET_L2_FC_PROTECTED;
    TEST_ASSERT_FALSE(net_arp_parse_frame(frame, n, &m));

    /* Truncated ARP payload is refused. */
    frame[1] &= (uint8_t)~NET_L2_FC_PROTECTED;
    TEST_ASSERT_FALSE(net_arp_parse_frame(frame, 24u + 8u + 27u, &m));
}

static void test_ctrl_validation_and_state(void)
{
    net_arp_ctrl_t c;
    net_arp_ctrl_init(&c);
    TEST_ASSERT_EQUAL_STRING("idle", net_arp_state_str(c.state));
    net_arp_cfg_t cfg = valid_cfg();
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(NULL, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, NULL));

    net_arp_cfg_t bad = cfg;
    bad.mode = (net_arp_mode_t)2;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad.channel = 15u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.interval_ms = NET_ARP_MIN_INTERVAL_MS - 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad.interval_ms = NET_ARP_MAX_INTERVAL_MS + 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.duration_ms = NET_ARP_MIN_DURATION_MS - 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad.duration_ms = NET_ARP_MAX_DURATION_MS + 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.victim_ip = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.victim_ip = bad.gateway_ip;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.victim_mac[0] = 0x01; /* multicast */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    memset(bad.attacker_mac, 0, 6);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    memcpy(bad.attacker_mac, bad.victim_mac, 6);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));
    bad = cfg;
    memcpy(bad.victim_mac, bad.gateway_mac, 6);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_confirm(&c, &bad));

    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_STRING("confirmed", net_arp_state_str(c.state));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, net_arp_ctrl_tick(&c, 0u, collect_tx, NULL));
    /* CONFIRMED -> stop returns to IDLE without sending. */
    collector_t col;
    memset(&col, 0, sizeof col);
    TEST_ASSERT_TRUE(net_arp_ctrl_stop_user(&c, 0u, collect_tx, &col));
    TEST_ASSERT_EQUAL(NET_ARP_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_size_t(0, col.count);

    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_start(&c, 1000u));
    TEST_ASSERT_EQUAL_STRING("running", net_arp_state_str(c.state));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, net_arp_ctrl_start(&c, 1000u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_tick(&c, 1000u, NULL, &col));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_tick(&c, 999u, collect_tx, &col));
    net_arp_ctrl_reset(&c);
    TEST_ASSERT_EQUAL(NET_ARP_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_UINT32(0, c.poison_sent);
}

static void test_ctrl_poison_rounds_restore_and_counters(void)
{
    net_arp_cfg_t cfg = valid_cfg();
    net_arp_ctrl_t c;
    collector_t col;
    memset(&col, 0, sizeof col);
    net_arp_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_start(&c, 1000000u));

    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 1000000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_UINT32(2, c.poison_sent);
    TEST_ASSERT_EQUAL_UINT32(0, c.poison_errors);
    TEST_ASSERT_EQUAL_size_t(2, col.count);

    net_arp_msg_t m;
    net_l2_data_t d;
    /* Victim poison: FromDS, gateway->victim, ARP reply gateway_ip at attacker_mac. */
    TEST_ASSERT_TRUE(net_l2_parse_data(col.data[0], col.len[0], &d));
    TEST_ASSERT_TRUE(d.from_ds);
    TEST_ASSERT_FALSE(d.to_ds);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.victim_mac, d.addr1, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr2, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.attacker_mac, d.addr3, 6);
    TEST_ASSERT_TRUE(net_arp_parse_frame(col.data[0], col.len[0], &m));
    TEST_ASSERT_EQUAL_UINT16(NET_ARP_OP_REPLY, m.op);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.attacker_mac, m.sha, 6);
    TEST_ASSERT_EQUAL_HEX32(cfg.gateway_ip, m.spa);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.victim_mac, m.tha, 6);
    TEST_ASSERT_EQUAL_HEX32(cfg.victim_ip, m.tpa);

    /* Gateway poison: ToDS, attacker->gateway, ARP reply victim_ip at attacker_mac. */
    TEST_ASSERT_TRUE(net_l2_parse_data(col.data[1], col.len[1], &d));
    TEST_ASSERT_TRUE(d.to_ds);
    TEST_ASSERT_FALSE(d.from_ds);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr1, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.attacker_mac, d.addr2, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr3, 6);
    TEST_ASSERT_TRUE(net_arp_parse_frame(col.data[1], col.len[1], &m));
    TEST_ASSERT_EQUAL_UINT16(NET_ARP_OP_REPLY, m.op);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.attacker_mac, m.sha, 6);
    TEST_ASSERT_EQUAL_HEX32(cfg.victim_ip, m.spa);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, m.tha, 6);
    TEST_ASSERT_EQUAL_HEX32(cfg.gateway_ip, m.tpa);

    /* Not due before interval. */
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 1500000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_size_t(2, col.count);
    TEST_ASSERT_EQUAL_UINT32(500, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(4500, c.remaining_ms);

    /* Second round at interval. */
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 2000000u, collect_tx, &col));
    TEST_ASSERT_EQUAL_UINT32(4, c.poison_sent);
    TEST_ASSERT_EQUAL_size_t(4, col.count);

    /* Duration end: done + restore rounds (3 repeats, both real mappings). */
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 6000000u, collect_tx, &col));
    TEST_ASSERT_EQUAL(NET_ARP_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(NET_ARP_STOP_DONE, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(4, c.poison_sent);
    TEST_ASSERT_EQUAL_UINT32(6, c.restore_sent);
    TEST_ASSERT_EQUAL_UINT32(0, c.restore_errors);
    TEST_ASSERT_TRUE(c.restore_attempted);
    TEST_ASSERT_TRUE(c.restore_ok);
    TEST_ASSERT_EQUAL_UINT32(5000, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0, c.remaining_ms);
    TEST_ASSERT_EQUAL_size_t(10, col.count);

    for (size_t round = 0; round < NET_ARP_RESTORE_REPEATS; round++) {
        const uint8_t *victim = col.data[4u + round * 2u];
        const size_t victim_len = col.len[4u + round * 2u];
        const uint8_t *gw = col.data[5u + round * 2u];
        const size_t gw_len = col.len[5u + round * 2u];
        /* Restore to victim: FromDS, gateway real MAC as SA/ARP sha. */
        TEST_ASSERT_TRUE(net_l2_parse_data(victim, victim_len, &d));
        TEST_ASSERT_TRUE(d.from_ds);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.victim_mac, d.addr1, 6);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr2, 6);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr3, 6);
        TEST_ASSERT_TRUE(net_arp_parse_frame(victim, victim_len, &m));
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, m.sha, 6);
        TEST_ASSERT_EQUAL_HEX32(cfg.gateway_ip, m.spa);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.victim_mac, m.tha, 6);
        TEST_ASSERT_EQUAL_HEX32(cfg.victim_ip, m.tpa);
        /* Restore to gateway: ToDS, victim real MAC as SA/ARP sha. */
        TEST_ASSERT_TRUE(net_l2_parse_data(gw, gw_len, &d));
        TEST_ASSERT_TRUE(d.to_ds);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr1, 6);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.victim_mac, d.addr2, 6);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr3, 6);
        TEST_ASSERT_TRUE(net_arp_parse_frame(gw, gw_len, &m));
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.victim_mac, m.sha, 6);
        TEST_ASSERT_EQUAL_HEX32(cfg.victim_ip, m.spa);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, m.tha, 6);
        TEST_ASSERT_EQUAL_HEX32(cfg.gateway_ip, m.tpa);
    }
}

static void test_ctrl_stop_error_and_timeout_paths(void)
{
    net_arp_cfg_t cfg = valid_cfg();
    net_arp_ctrl_t c;
    collector_t col;
    memset(&col, 0, sizeof col);
    net_arp_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 0u, collect_tx, &col));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 1500000u, collect_tx, &col));
    TEST_ASSERT_TRUE(net_arp_ctrl_stop_user(&c, 1500000u, collect_tx, &col));
    TEST_ASSERT_EQUAL(NET_ARP_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(NET_ARP_STOP_USER, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("user", net_arp_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(6, c.restore_sent);
    TEST_ASSERT_TRUE(c.restore_ok);
    TEST_ASSERT_FALSE(net_arp_ctrl_stop_user(&c, 1600000u, collect_tx, &col));

    /* Stop without a TX callback: no restore, restore_ok false. */
    net_arp_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_start(&c, 0u));
    TEST_ASSERT_TRUE(net_arp_ctrl_stop(&c, 500000u, NET_ARP_STOP_USER, NULL, NULL));
    TEST_ASSERT_FALSE(c.restore_attempted);
    TEST_ASSERT_FALSE(c.restore_ok);
    TEST_ASSERT_EQUAL_UINT32(0, c.restore_sent);

    /* Timeout past duration + grace. */
    memset(&col, 0, sizeof col);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 0u, collect_tx, &col));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 5000000u + 1000000u + 1u, collect_tx, &col));
    TEST_ASSERT_EQUAL(NET_ARP_STOP_TIMEOUT, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("timeout", net_arp_stop_reason_str(c.stop_reason));
    TEST_ASSERT_TRUE(c.restore_ok);

    /* TX failure stops with ERROR and still attempts restore. */
    memset(&col, 0, sizeof col);
    col.fail_at = 2; /* second poison frame fails once */
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_IO, net_arp_ctrl_tick(&c, 0u, collect_tx, &col));
    TEST_ASSERT_EQUAL(NET_ARP_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(NET_ARP_STOP_ERROR, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("error", net_arp_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(1, c.poison_sent);
    TEST_ASSERT_EQUAL_UINT32(1, c.poison_errors);
    TEST_ASSERT_TRUE(c.restore_attempted);
    TEST_ASSERT_TRUE(c.restore_ok);
    TEST_ASSERT_EQUAL_UINT32(6, c.restore_sent);
}

static void test_ctrl_forwarding_rewrite_and_guards(void)
{
    net_arp_cfg_t cfg = valid_cfg();
    const uint8_t payload[12] = {0x45, 0x00, 0x00, 0x28, 1, 2, 3, 4, 5, 6, 7, 8};
    uint8_t frame[128];
    size_t n =
        net_l2_build_data(true, false, cfg.gateway_mac, cfg.victim_mac, cfg.gateway_mac, 0x0123u,
                          NET_L2_ETHERTYPE_IPV4, payload, sizeof payload, frame, sizeof frame);
    TEST_ASSERT_TRUE(n > 32u);

    net_arp_ctrl_t c;
    collector_t col;
    memset(&col, 0, sizeof col);
    net_arp_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, net_arp_ctrl_forward(&c, NULL, n, collect_tx, &col));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, net_arp_ctrl_forward(&c, frame, n, collect_tx, &col));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_tick(&c, 0u, collect_tx, &col));
    col.count = 0u;

    /* Poison-only: counted as RX, not forwarded. */
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_forward(&c, frame, n, collect_tx, &col));
    TEST_ASSERT_EQUAL_UINT32(1, c.rx_frames);
    TEST_ASSERT_EQUAL_UINT32(0, c.forwarded);
    TEST_ASSERT_EQUAL_size_t(0, col.count);

    /* Forward mode: rewrite addr2 to attacker MAC, keep payload/seq/ethertype. */
    net_arp_ctrl_t cf;
    net_arp_ctrl_init(&cf);
    cfg.mode = NET_ARP_MODE_FORWARD;
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_confirm(&cf, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_start(&cf, 0u));
    TEST_ASSERT_EQUAL_STRING("forward", net_arp_mode_str(cfg.mode));
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_forward(&cf, frame, n, collect_tx, &col));
    TEST_ASSERT_EQUAL_UINT32(1, cf.rx_frames);
    TEST_ASSERT_EQUAL_UINT32(1, cf.forwarded);
    TEST_ASSERT_EQUAL_UINT32(0, cf.forward_errors);
    TEST_ASSERT_EQUAL_size_t(1, col.count);
    net_l2_data_t d;
    TEST_ASSERT_TRUE(net_l2_parse_data(col.data[0], col.len[0], &d));
    TEST_ASSERT_TRUE(d.to_ds);
    TEST_ASSERT_FALSE(d.from_ds);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr1, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.attacker_mac, d.addr2, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(cfg.gateway_mac, d.addr3, 6);
    TEST_ASSERT_EQUAL_UINT16(0x0123, d.seq_ctrl);
    TEST_ASSERT_EQUAL_HEX16(NET_L2_ETHERTYPE_IPV4, d.ethertype);
    TEST_ASSERT_EQUAL_size_t(sizeof payload, d.payload_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, d.payload, sizeof payload);

    /* Frames from the attacker (loop guard), another MAC, wrong DA or FromDS are ignored. */
    uint8_t other[128];
    size_t on =
        net_l2_build_data(true, false, cfg.gateway_mac, cfg.attacker_mac, cfg.gateway_mac, 0u,
                          NET_L2_ETHERTYPE_IPV4, payload, sizeof payload, other, sizeof other);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_forward(&cf, other, on, collect_tx, &col));
    const uint8_t stranger[6] = {0x12, 0x34, 0x56, 0x78, 0x9A, 0xBC};
    on = net_l2_build_data(true, false, cfg.gateway_mac, stranger, cfg.gateway_mac, 0u,
                           NET_L2_ETHERTYPE_IPV4, payload, sizeof payload, other, sizeof other);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_forward(&cf, other, on, collect_tx, &col));
    on = net_l2_build_data(true, false, cfg.gateway_mac, cfg.victim_mac, stranger, 0u,
                           NET_L2_ETHERTYPE_IPV4, payload, sizeof payload, other, sizeof other);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_forward(&cf, other, on, collect_tx, &col));
    on = net_l2_build_data(false, true, cfg.gateway_mac, cfg.victim_mac, cfg.gateway_mac, 0u,
                           NET_L2_ETHERTYPE_IPV4, payload, sizeof payload, other, sizeof other);
    TEST_ASSERT_EQUAL(AKN_OK, net_arp_ctrl_forward(&cf, other, on, collect_tx, &col));
    TEST_ASSERT_EQUAL_UINT32(1, cf.rx_frames);
    TEST_ASSERT_EQUAL_UINT32(1, cf.forwarded);

    /* TX failure on forward is counted and returned. */
    col.fail_at = (int)col.count + 1;
    TEST_ASSERT_EQUAL(AKN_ERR_IO, net_arp_ctrl_forward(&cf, frame, n, collect_tx, &col));
    TEST_ASSERT_EQUAL_UINT32(2, cf.rx_frames);
    TEST_ASSERT_EQUAL_UINT32(1, cf.forwarded);
    TEST_ASSERT_EQUAL_UINT32(1, cf.forward_errors);
}

static void test_strings(void)
{
    TEST_ASSERT_EQUAL_STRING("idle", net_arp_state_str(NET_ARP_STATE_IDLE));
    TEST_ASSERT_EQUAL_STRING("confirmed", net_arp_state_str(NET_ARP_STATE_CONFIRMED));
    TEST_ASSERT_EQUAL_STRING("running", net_arp_state_str(NET_ARP_STATE_RUNNING));
    TEST_ASSERT_EQUAL_STRING("stopped", net_arp_state_str(NET_ARP_STATE_STOPPED));
    TEST_ASSERT_EQUAL_STRING("none", net_arp_stop_reason_str(NET_ARP_STOP_NONE));
    TEST_ASSERT_EQUAL_STRING("done", net_arp_stop_reason_str(NET_ARP_STOP_DONE));
    TEST_ASSERT_EQUAL_STRING("user", net_arp_stop_reason_str(NET_ARP_STOP_USER));
    TEST_ASSERT_EQUAL_STRING("error", net_arp_stop_reason_str(NET_ARP_STOP_ERROR));
    TEST_ASSERT_EQUAL_STRING("timeout", net_arp_stop_reason_str(NET_ARP_STOP_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("poison-only", net_arp_mode_str(NET_ARP_MODE_POISON_ONLY));
    TEST_ASSERT_EQUAL_STRING("forward", net_arp_mode_str(NET_ARP_MODE_FORWARD));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_l2_build_data_frame_vector);
    RUN_TEST(test_l2_parse_offsets_and_bounds);
    RUN_TEST(test_arp_build_parse_roundtrip);
    RUN_TEST(test_arp_frame_extract_only_arp_ethertype);
    RUN_TEST(test_ctrl_validation_and_state);
    RUN_TEST(test_ctrl_poison_rounds_restore_and_counters);
    RUN_TEST(test_ctrl_stop_error_and_timeout_paths);
    RUN_TEST(test_ctrl_forwarding_rewrite_and_guards);
    RUN_TEST(test_strings);
    return UNITY_END();
}
