/*
 * test_node_link.c — pure main-side Node Link core (node_link.h, TASKS.md
 * AKN-0030, ADR-0077). Host-only: node table, discovery, retry/seq matching,
 * late/duplicate rejection, STATUS, SCAN chunk assembly errors, bounded
 * DEAUTH/BEACON state machines, error mapping and stop-from-any-state.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "akn_err.h"
#include "node_link.h"
#include "node_proto.h"
#include "unity.h"

#define CAP_MAX 32u

typedef struct {
    bool has_dst;
    uint8_t dst[6];
    size_t len;
    uint8_t data[NODE_PROTO_MAX_FRAME];
} sent_t;

typedef struct {
    sent_t frames[CAP_MAX];
    size_t count;
} capture_t;

static capture_t s_cap;
static node_link_t s_link;
static const uint8_t k_node1[6] = {0x02, 0x41, 0x4B, 0x4E, 0x00, 0x01};
static const uint8_t k_node2[6] = {0x02, 0x41, 0x4B, 0x4E, 0x00, 0x02};
static const uint8_t k_bssid[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_client[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};

void setUp(void)
{}

void tearDown(void)
{}

static akn_err_t cap_send(void *ctx, const uint8_t *dst_mac, const uint8_t *frame, size_t len)
{
    (void)ctx;
    if (s_cap.count >= CAP_MAX) {
        return AKN_ERR_NO_SPACE;
    }
    sent_t *it = &s_cap.frames[s_cap.count];
    memset(it, 0, sizeof(*it));
    it->has_dst = dst_mac != NULL;
    if (dst_mac != NULL) {
        memcpy(it->dst, dst_mac, 6u);
    }
    it->len = len;
    if (len > 0u && len <= sizeof(it->data)) {
        memcpy(it->data, frame, len);
    }
    s_cap.count++;
    return AKN_OK;
}

static void reset(void)
{
    memset(&s_cap, 0, sizeof(s_cap));
    node_link_init(&s_link, cap_send, NULL);
}

static node_frame_t decode_sent(size_t idx)
{
    node_frame_t f;
    TEST_ASSERT_TRUE(idx < s_cap.count);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(s_cap.frames[idx].data, s_cap.frames[idx].len,
                                                     &f));
    return f;
}

static void push_frame(const uint8_t *frame, size_t len, const uint8_t *src, int8_t rssi,
                       bool has_rssi, uint64_t now_us)
{
    node_link_on_frame(&s_link, frame, len, now_us, src, rssi, has_rssi);
}

static size_t make_pong(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq, uint32_t uptime)
{
    node_pong_t p = {.uptime_ms = uptime};
    return node_encode_pong(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, &p);
}

static size_t make_status(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq,
                          const node_status_t *st)
{
    return node_encode_status(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, st);
}

static size_t make_error(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq, uint16_t code)
{
    node_error_t e = {.code = code};
    return node_encode_error(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, &e);
}

static size_t make_ack(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq,
                       uint8_t acked_type, uint8_t status)
{
    node_ack_t a = {.acked_type = acked_type, .status = status};
    return node_encode_ack(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, &a);
}

static void discover_two_nodes(void)
{
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_discover(&s_link, 0u, 3000u));
    uint8_t f[NODE_PROTO_MAX_FRAME];
    size_t n = make_pong(f, sizeof f, 1u, s_link.seq, 12000u);
    push_frame(f, n, k_node1, -42, true, 100000u);
    n = make_pong(f, sizeof f, 2u, s_link.seq, 34000u);
    push_frame(f, n, k_node2, -60, false, 200000u);
    node_link_tick(&s_link, 1000000u);
    node_link_tick(&s_link, 3000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_size_t(2u, s_link.node_count);
    TEST_ASSERT_FALSE(node_link_busy(&s_link));
    s_link.retries_sent = 0u;
}

/* ---- tests ------------------------------------------------------------------------------ */

static void test_discovery_broadcast_ping_and_pong_table(void)
{
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_discover(&s_link, 0u, 1999u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_discover(&s_link, 0u, 5001u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_discover(&s_link, 0u, 3000u));
    TEST_ASSERT_EQUAL_size_t(1u, s_cap.count);
    node_frame_t f = decode_sent(0u);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PING, f.type);
    TEST_ASSERT_EQUAL_UINT16(0u, f.node_id);
    TEST_ASSERT_FALSE(s_cap.frames[0].has_dst); /* broadcast */
    TEST_ASSERT_EQUAL_UINT16(1u, s_link.seq);
    /* A second operation while discovering is refused. */
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, node_link_ping(&s_link, 0u, 1u));

    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = make_pong(frame, sizeof frame, 1u, s_link.seq, 123456u);
    push_frame(frame, n, k_node1, -48, true, 500000u);
    n = make_pong(frame, sizeof frame, 2u, s_link.seq, 9000u);
    push_frame(frame, n, k_node2, -70, false, 600000u);
    /* Every PONG adds a node; the window still runs to collect all. */
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    TEST_ASSERT_EQUAL_size_t(2u, s_link.node_count);
    const node_link_node_t *n1 = node_link_find(&s_link, 1u);
    TEST_ASSERT_NOT_NULL(n1);
    TEST_ASSERT_TRUE(n1->has_mac);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_node1, n1->mac, 6u);
    TEST_ASSERT_TRUE(n1->has_uptime);
    TEST_ASSERT_EQUAL_UINT32(123456u, n1->uptime_ms);
    TEST_ASSERT_TRUE(n1->has_rssi);
    TEST_ASSERT_EQUAL_INT8(-48, n1->rssi);
    const node_link_node_t *n2 = node_link_find(&s_link, 2u);
    TEST_ASSERT_NOT_NULL(n2);
    TEST_ASSERT_FALSE(n2->has_rssi);

    /* Retries use the same seq inside the window. */
    node_link_tick(&s_link, 1000000u);
    TEST_ASSERT_EQUAL_size_t(2u, s_cap.count);
    TEST_ASSERT_EQUAL_UINT16(1u, decode_sent(1u).seq);
    node_link_tick(&s_link, 2000000u);
    TEST_ASSERT_EQUAL_size_t(3u, s_cap.count);
    TEST_ASSERT_EQUAL_UINT16(2u, s_link.retries_sent);
    node_link_tick(&s_link, 3000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_DONE, s_link.stop_reason);
    /* A late PONG after the window is rejected. */
    n = make_pong(frame, sizeof frame, 3u, s_link.seq, 1u);
    push_frame(frame, n, k_node2, -50, false, 3100000u);
    TEST_ASSERT_EQUAL_UINT32(1u, s_link.late_replies);
    TEST_ASSERT_EQUAL_size_t(2u, s_link.node_count);
}

static void test_node_table_max_eight(void)
{
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_discover(&s_link, 0u, 2000u));
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    for (uint16_t id = 1u; id <= 10u; id++) {
        size_t n = make_pong(frame, sizeof frame, id, s_link.seq, id * 1000u);
        push_frame(frame, n, k_node1, -40, false, 1000u);
    }
    TEST_ASSERT_EQUAL_size_t(8u, s_link.node_count);
    TEST_ASSERT_NULL(node_link_find(&s_link, 9u));
    node_link_tick(&s_link, 2000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
}

static void test_ping_unicast_retry_and_late_duplicate_rejection(void)
{
    discover_two_nodes();
    size_t before = s_cap.count;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_ping(&s_link, 4000000u, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ping(&s_link, 4000000u, 1u));
    TEST_ASSERT_EQUAL_size_t(before + 1u, s_cap.count);
    node_frame_t f = decode_sent(before);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PING, f.type);
    TEST_ASSERT_EQUAL_UINT16(1u, f.node_id);
    TEST_ASSERT_TRUE(s_cap.frames[before].has_dst);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_node1, s_cap.frames[before].dst, 6u);
    uint16_t seq = f.seq;

    /* No reply: retry twice with the same seq, then timeout. */
    node_link_tick(&s_link, 5000000u);
    TEST_ASSERT_EQUAL_size_t(before + 2u, s_cap.count);
    TEST_ASSERT_EQUAL_UINT16(seq, decode_sent(before + 1u).seq);
    node_link_tick(&s_link, 6000000u);
    TEST_ASSERT_EQUAL_size_t(before + 3u, s_cap.count);
    TEST_ASSERT_EQUAL_UINT16(seq, decode_sent(before + 2u).seq);
    TEST_ASSERT_EQUAL_UINT16(2u, s_link.retries_sent);
    node_link_tick(&s_link, 7000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_TIMEOUT, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_TIMEOUT, s_link.stop_reason);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_TIMEOUT, s_link.last_err);

    /* Late reply for the timed-out seq is rejected. */
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = make_pong(frame, sizeof frame, 1u, seq, 999u);
    push_frame(frame, n, k_node1, -40, false, 7100000u);
    TEST_ASSERT_EQUAL_UINT32(1u, s_link.late_replies);
    TEST_ASSERT_EQUAL_UINT32(12000u, node_link_find(&s_link, 1u)->uptime_ms);

    /* A reply completes; a duplicate is rejected and does not change the result. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ping(&s_link, 8000000u, 1u));
    seq = s_link.seq;
    n = make_pong(frame, sizeof frame, 1u, seq, 55000u);
    push_frame(frame, n, k_node1, -41, false, 8100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_TRUE(s_link.has_pong);
    TEST_ASSERT_EQUAL_UINT32(55000u, s_link.last_pong.uptime_ms);
    n = make_pong(frame, sizeof frame, 1u, seq, 66000u);
    push_frame(frame, n, k_node1, -41, false, 8200000u);
    TEST_ASSERT_EQUAL_UINT32(2u, s_link.late_replies);
    TEST_ASSERT_EQUAL_UINT32(55000u, s_link.last_pong.uptime_ms);
}

static void test_status_reply_error_and_mapping(void)
{
    discover_two_nodes();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_status(&s_link, 4000000u, 1u));
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_status_t st = {
        .uptime_ms = 345000u,
        .channel = 1u,
        .last_error = NODE_ERR_NONE,
        .tx_ok = 42u,
        .tx_err = 3u,
    };
    size_t n = make_status(frame, sizeof frame, 1u, s_link.seq, &st);
    push_frame(frame, n, k_node1, -45, false, 4100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_TRUE(s_link.has_status);
    TEST_ASSERT_EQUAL_UINT32(345000u, s_link.last_status.uptime_ms);
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.last_status.channel);
    TEST_ASSERT_EQUAL_UINT32(42u, s_link.last_status.tx_ok);
    TEST_ASSERT_EQUAL_UINT32(3u, s_link.last_status.tx_err);
    const node_link_node_t *node = node_link_find(&s_link, 1u);
    TEST_ASSERT_TRUE(node->has_status);
    TEST_ASSERT_EQUAL_UINT8(1u, node->status.channel);

    /* Wrong node id with the matching seq is dropped. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_status(&s_link, 5000000u, 1u));
    uint16_t seq = s_link.seq;
    n = make_status(frame, sizeof frame, 2u, seq, &st);
    push_frame(frame, n, k_node2, -45, false, 5100000u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    /* ERROR frame maps to akn_err and stops the wait. */
    n = make_error(frame, sizeof frame, 1u, seq, NODE_ERR_BUSY);
    push_frame(frame, n, k_node1, -45, false, 5200000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_UINT16(NODE_ERR_BUSY, s_link.node_error);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, s_link.last_err);
    TEST_ASSERT_EQUAL_STRING("busy", node_link_error_str(NODE_ERR_BUSY));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, node_link_error_to_err(NODE_ERR_RADIO));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, node_link_error_to_err(NODE_ERR_NOT_RUNNING));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_NOT_SUPPORTED,
                          node_link_error_to_err(NODE_ERR_UNSUPPORTED));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_error_to_err(NODE_ERR_NONE));
}

static node_scan_ap_t make_ap(uint8_t seed, uint8_t ch, int8_t rssi, const char *ssid)
{
    node_scan_ap_t ap;
    memset(&ap, 0, sizeof(ap));
    ap.bssid[0] = 0x02u;
    ap.bssid[5] = seed;
    ap.channel = ch;
    ap.rssi = rssi;
    ap.ssid_len = (uint8_t)strlen(ssid);
    memcpy(ap.ssid, ssid, ap.ssid_len);
    return ap;
}

static size_t make_chunk(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq,
                         const node_scan_result_t *res)
{
    return node_encode_scan_result(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, res);
}

static void test_scan_chunk_assembly_and_errors(void)
{
    discover_two_nodes();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_scan(&s_link, 4000000u, 1u));
    uint16_t seq = s_link.seq;
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_scan_result_t c0;
    memset(&c0, 0, sizeof(c0));
    c0.chunk_idx = 0u;
    c0.chunk_total = 2u;
    c0.count = 2u;
    c0.aps[0] = make_ap(1u, 6u, -40, "LabNet");
    c0.aps[1] = make_ap(2u, 11u, -55, "Other");
    size_t n = make_chunk(frame, sizeof frame, 1u, seq, &c0);
    push_frame(frame, n, k_node1, -40, false, 4100000u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    TEST_ASSERT_EQUAL_UINT8(1u, (uint8_t)s_link.scan.chunk_mask);
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.scan.chunks_received);
    node_scan_result_t c1;
    memset(&c1, 0, sizeof(c1));
    c1.chunk_idx = 1u;
    c1.chunk_total = 2u;
    c1.count = 1u;
    c1.aps[0] = make_ap(3u, 1u, -70, "");
    n = make_chunk(frame, sizeof frame, 1u, seq, &c1);
    push_frame(frame, n, k_node1, -40, false, 4200000u);
    /* chunk_mask above is 0b11 only after; before it was 0b01. */
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_TRUE(s_link.scan.complete);
    TEST_ASSERT_EQUAL_UINT8(2u, s_link.scan.chunks_total);
    TEST_ASSERT_EQUAL_UINT8(2u, s_link.scan.chunks_received);
    TEST_ASSERT_EQUAL_UINT8(3u, s_link.scan.count);
    TEST_ASSERT_EQUAL_UINT8(6u, s_link.scan.aps[0].channel);
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.scan.aps[2].channel);

    /* Duplicate/overlapping chunk is an error. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_scan(&s_link, 5000000u, 1u));
    seq = s_link.seq;
    n = make_chunk(frame, sizeof frame, 1u, seq, &c0);
    push_frame(frame, n, k_node1, -40, false, 5100000u);
    push_frame(frame, n, k_node1, -40, false, 5200000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, s_link.last_err);

    /* Missing chunk: waits for the 5 s window, then times out. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_scan(&s_link, 6000000u, 1u));
    seq = s_link.seq;
    n = make_chunk(frame, sizeof frame, 1u, seq, &c0);
    push_frame(frame, n, k_node1, -40, false, 6100000u);
    node_link_tick(&s_link, 9000000u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link)); /* still inside the 5 s window */
    node_link_tick(&s_link, 11000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_TIMEOUT, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_TIMEOUT, s_link.stop_reason);

    /* Chunk total mismatch is an error. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_scan(&s_link, 12000000u, 1u));
    seq = s_link.seq;
    n = make_chunk(frame, sizeof frame, 1u, seq, &c0);
    push_frame(frame, n, k_node1, -40, false, 12100000u);
    node_scan_result_t bad = c1;
    bad.chunk_total = 3u;
    bad.chunk_idx = 1u;
    n = make_chunk(frame, sizeof frame, 1u, seq, &bad);
    push_frame(frame, n, k_node1, -40, false, 12200000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);

    /* Empty scan: one chunk with count 0 completes. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_scan(&s_link, 13000000u, 1u));
    node_scan_result_t empty;
    memset(&empty, 0, sizeof(empty));
    empty.chunk_idx = 0u;
    empty.chunk_total = 1u;
    empty.count = 0u;
    n = make_chunk(frame, sizeof frame, 1u, s_link.seq, &empty);
    push_frame(frame, n, k_node1, -40, false, 13100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_UINT8(0u, s_link.scan.count);
}

static void test_deauth_bounds_done_and_timeout(void)
{
    discover_two_nodes();
    node_link_deauth_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    memcpy(cfg.bssid, k_bssid, 6u);
    memcpy(cfg.client, k_client, 6u);
    cfg.broadcast = false;
    cfg.channel = 6u;
    cfg.reason = 7u;
    cfg.duration_ms = 500u;
    cfg.interval_ms = 100u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_validate_deauth(&cfg));

    node_link_deauth_cfg_t bad = cfg;
    bad.duration_ms = 99u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    bad.duration_ms = 3001u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    bad.interval_ms = 19u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    bad.interval_ms = 501u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    memcpy(bad.client, bad.bssid, 6u);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    memset(bad.bssid, 0xFF, 6u);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    memset(bad.bssid, 0, 6u);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    bad.bssid[0] = 0x01u; /* multicast */
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));
    bad = cfg;
    bad.reason = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_deauth(&bad));

    size_t before = s_cap.count;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_deauth(&s_link, 4000000u, 1u, &cfg));
    node_frame_t f = decode_sent(before);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_DEAUTH_REQ, f.type);
    node_deauth_req_t req;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_deauth_req(&f, &req));
    TEST_ASSERT_FALSE(req.broadcast);
    TEST_ASSERT_EQUAL_UINT8(6u, req.channel);
    TEST_ASSERT_EQUAL_UINT16(500u, req.duration_ms);
    TEST_ASSERT_EQUAL_UINT16(100u, req.interval_ms);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_client, req.client, 6u);
    /* Deauth does not retry while the node runs it. */
    node_link_tick(&s_link, 5000000u);
    TEST_ASSERT_EQUAL_size_t(before + 1u, s_cap.count);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_deauth_done_t done = {.sent = 5u, .tx_ok = 5u, .tx_err = 0u,
                               .reason = NODE_DEAUTH_DONE_COMPLETED};
    size_t n = node_encode_deauth_done(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, s_link.seq,
                                       &done);
    push_frame(frame, n, k_node1, -40, false, 4600000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_TRUE(s_link.has_deauth_done);
    TEST_ASSERT_EQUAL_UINT32(5u, s_link.deauth_done.sent);
    TEST_ASSERT_EQUAL_UINT32(5u, s_link.deauth_done.tx_ok);

    /* Broadcast flag is encoded; timeout after duration + margin. */
    cfg.broadcast = true;
    memset(cfg.client, 0, 6u);
    before = s_cap.count;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_deauth(&s_link, 10000000u, 1u, &cfg));
    f = decode_sent(before);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_deauth_req(&f, &req));
    TEST_ASSERT_TRUE(req.broadcast);
    node_link_tick(&s_link, 12000000u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    node_link_tick(&s_link, 12500000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_TIMEOUT, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_TIMEOUT, s_link.stop_reason);
}

static void test_beacon_start_stop_duration_autostop_and_errors(void)
{
    discover_two_nodes();
    node_link_beacon_cfg_t cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.channel = 6u;
    cfg.ssid_len = 7u;
    memcpy(cfg.ssid, "AKN-Lab", 7u);
    cfg.interval_ms = 100u;
    cfg.duration_ms = 30000u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_validate_beacon(&cfg));

    node_link_beacon_cfg_t bad = cfg;
    bad.channel = 15u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_beacon(&bad));
    bad = cfg;
    bad.interval_ms = 19u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_beacon(&bad));
    bad = cfg;
    bad.interval_ms = 1001u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_beacon(&bad));
    bad = cfg;
    bad.duration_ms = 4999u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_beacon(&bad));
    bad = cfg;
    bad.duration_ms = 60001u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_beacon(&bad));
    bad = cfg;
    bad.ssid_len = 33u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_beacon(&bad));

    size_t before = s_cap.count;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_start(&s_link, 4000000u, 1u, &cfg));
    node_frame_t f = decode_sent(before);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BEACON_START, f.type);
    node_beacon_start_t req;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_beacon_start(&f, &req));
    TEST_ASSERT_EQUAL_UINT8(1u, req.ssid_count);
    TEST_ASSERT_EQUAL_UINT8(7u, req.ssid_len[0]);
    TEST_ASSERT_EQUAL_UINT16(100u, req.interval_ms);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BEACON_START,
                        NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -40, false, 4100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_BEACON_ACTIVE, s_link.state);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_NONE, s_link.done);

    /* Requested duration (30 s) sends BEACON_STOP automatically. */
    node_link_tick(&s_link, 34200000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_BEACON_STOP, s_link.state);
    TEST_ASSERT_EQUAL_size_t(before + 2u, s_cap.count);
    f = decode_sent(before + 1u);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BEACON_STOP, f.type);
    n = make_ack(frame, sizeof frame, 1u, f.seq, NODE_MSG_BEACON_STOP, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -40, false, 34210000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_DURATION, s_link.stop_reason);

    /* Manual stop: BEACON_STOP + ACK -> USER. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_start(&s_link, 40000000u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BEACON_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -40, false, 40100000u);
    before = s_cap.count;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY,
                          node_link_beacon_start(&s_link, 40200000u, 1u, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_stop(&s_link, 40200000u));
    f = decode_sent(before);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BEACON_STOP, f.type);
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BEACON_STOP, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -40, false, 40300000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_USER, s_link.stop_reason);

    /* 60 s duration: the node auto-stops; no BEACON_STOP is sent. */
    cfg.duration_ms = 60000u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_start(&s_link, 50000000u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BEACON_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -40, false, 50100000u);
    before = s_cap.count;
    node_link_tick(&s_link, 109000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_BEACON_ACTIVE, s_link.state);
    node_link_tick(&s_link, 111000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_AUTO_STOP, s_link.stop_reason);
    TEST_ASSERT_TRUE(s_link.beacon_auto_stopped);
    TEST_ASSERT_EQUAL_size_t(before, s_cap.count);

    /* Node ERROR (busy) on BEACON_START maps to error. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_start(&s_link, 120000000u, 1u, &cfg));
    n = make_error(frame, sizeof frame, 1u, s_link.seq, NODE_ERR_BUSY);
    push_frame(frame, n, k_node1, -40, false, 120100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_UINT16(NODE_ERR_BUSY, s_link.node_error);

    /* BEACON_STOP ACK NOT_RUNNING means the node already auto-stopped. */
    cfg.duration_ms = 10000u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_start(&s_link, 130000000u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BEACON_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -40, false, 130100000u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_stop(&s_link, 130200000u));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BEACON_STOP,
                 NODE_ERR_NOT_RUNNING);
    push_frame(frame, n, k_node1, -40, false, 130300000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_AUTO_STOP, s_link.stop_reason);
    TEST_ASSERT_TRUE(s_link.beacon_auto_stopped);
}

static void test_stop_from_every_state_and_labels(void)
{
    reset();
    TEST_ASSERT_FALSE(node_link_stop(&s_link, 0u));
    /* Discovery. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_discover(&s_link, 0u, 3000u));
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 1u));
    TEST_ASSERT_FALSE(node_link_busy(&s_link));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ABORTED, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_ABORTED, s_link.stop_reason);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_pong_t pong = {.uptime_ms = 5000u};
    size_t pn = node_encode_pong(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 1u, &pong);
    push_frame(frame, pn, k_node1, -40, false, 10u);
    /* No node discovered while idle; the reply is late, not a new node. */
    TEST_ASSERT_EQUAL_size_t(0u, s_link.node_count);

    /* Ping, Status, Scan, Deauth, Beacon start/active/stop all abort locally. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ping(&s_link, 100u, 1u));
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 101u));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ABORTED, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_status(&s_link, 200u, 1u));
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 201u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_scan(&s_link, 300u, 1u));
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 301u));
    node_link_deauth_cfg_t dc;
    memset(&dc, 0, sizeof dc);
    memcpy(dc.bssid, k_bssid, 6u);
    dc.broadcast = true;
    dc.channel = 6u;
    dc.reason = 7u;
    dc.duration_ms = 100u;
    dc.interval_ms = 20u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_deauth(&s_link, 400u, 1u, &dc));
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 401u));
    node_link_beacon_cfg_t bc;
    memset(&bc, 0, sizeof bc);
    bc.channel = 6u;
    bc.ssid_len = 3u;
    memcpy(bc.ssid, "lab", 3u);
    bc.interval_ms = 20u;
    bc.duration_ms = 5000u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_start(&s_link, 500u, 1u, &bc));
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 501u));
    /* Beacon active, then stop. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_beacon_start(&s_link, 600u, 1u, &bc));
    size_t n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BEACON_START,
                        NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -40, false, 601u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_BEACON_ACTIVE, s_link.state);
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 602u));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ABORTED, s_link.done);

    /* Labels and error strings. */
    TEST_ASSERT_EQUAL_STRING("idle", node_link_state_str(NODE_LINK_STATE_IDLE));
    TEST_ASSERT_EQUAL_STRING("beacon active", node_link_state_str(NODE_LINK_STATE_BEACON_ACTIVE));
    TEST_ASSERT_EQUAL_STRING("ok", node_link_done_str(NODE_LINK_DONE_OK));
    TEST_ASSERT_EQUAL_STRING("timeout", node_link_done_str(NODE_LINK_DONE_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("auto-stop", node_link_stop_reason_str(NODE_LINK_STOP_AUTO_STOP));
    TEST_ASSERT_EQUAL_STRING("none", node_link_error_str(NODE_ERR_NONE));
    TEST_ASSERT_EQUAL_STRING("radio", node_link_error_str(NODE_ERR_RADIO));
    TEST_ASSERT_EQUAL_STRING("unknown", node_link_error_str(99u));
}

static size_t make_pmkid_result(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq,
                                uint8_t idx, uint8_t total, uint8_t kind, uint16_t total_len,
                                const uint8_t *ssid, uint8_t ssid_len, const uint8_t bssid[6],
                                const uint8_t *data, uint8_t data_len)
{
    node_pmkid_result_t r;
    memset(&r, 0, sizeof r);
    r.chunk_idx = idx;
    r.chunk_total = total;
    r.total_len = total_len;
    r.kind = kind;
    r.ssid_len = ssid_len;
    if (ssid_len > 0u) {
        memcpy(r.ssid, ssid, ssid_len);
    }
    memcpy(r.bssid, bssid, 6u);
    r.data_len = data_len;
    memcpy(r.data, data, data_len);
    return node_encode_pmkid_result(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, &r);
}

static size_t make_pmkid_done_frame(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq,
                                    uint32_t rx, uint32_t eapol, uint8_t pmkid, uint8_t hs,
                                    uint8_t reason)
{
    node_pmkid_done_t d = {.rx_frames = rx,
                           .eapol_frames = eapol,
                           .pmkid_count = pmkid,
                           .hs_count = hs,
                           .tx_err = 0u,
                           .rx_err = 0u,
                           .stop_reason = reason};
    return node_encode_pmkid_done(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, &d);
}

static void test_pmkid_start_results_done_and_validation(void)
{
    node_link_pmkid_cfg_t cfg = {.channel = 6u, .duration_s = 15u};
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_validate_pmkid(&cfg));
    node_link_pmkid_cfg_t bad = cfg;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_pmkid(&bad));
    bad.channel = 15u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_pmkid(&bad));
    bad = cfg;
    bad.duration_s = 4u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_pmkid(&bad));
    bad.duration_s = 61u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_pmkid(&bad));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_pmkid(NULL));

    reset();
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_pmkid_start(&s_link, 0u, 0u, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_pmkid_start(&s_link, 0u, 1u, &bad));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, node_link_pmkid_start(&s_link, 1u, 1u, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, node_link_pmkid_stop(&s_link, 1u));
    node_frame_t f = decode_sent(0u);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PMKID_START, f.type);
    node_pmkid_start_t req;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_pmkid_start(&f, &req));
    TEST_ASSERT_EQUAL_UINT8(6u, req.channel);
    TEST_ASSERT_EQUAL_UINT8(15u, req.duration_s);

    /* ACK -> running. */
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_PMKID_RUNNING, s_link.state);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_NONE, s_link.done);

    /* A 250-byte finding in two ordered chunks (ssid "LabNet"). */
    static const uint8_t k_ssid[6] = {'L', 'a', 'b', 'N', 'e', 't'};
    uint8_t line[250];
    for (size_t i = 0u; i < sizeof line; i++) {
        line[i] = (uint8_t)('A' + (i % 26u));
    }
    uint16_t seq = s_link.seq;
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 0u, 2u, (uint8_t)NODE_PMKID_KIND_PMKID, 250u,
                          k_ssid, 6u, k_bssid, line, 200u);
    push_frame(frame, n, k_node1, -50, true, 200000u);
    TEST_ASSERT_TRUE(s_link.pmkid.assembling);
    TEST_ASSERT_EQUAL_UINT8(0u, s_link.pmkid.count);
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 1u, 2u, (uint8_t)NODE_PMKID_KIND_PMKID, 250u,
                          k_ssid, 6u, k_bssid, line + 200u, 50u);
    push_frame(frame, n, k_node1, -50, true, 300000u);
    TEST_ASSERT_FALSE(s_link.pmkid.assembling);
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.pmkid.count);
    const node_link_pmkid_finding_t *fd = &s_link.pmkid.findings[0];
    TEST_ASSERT_EQUAL_UINT8(NODE_PMKID_KIND_PMKID, fd->kind);
    TEST_ASSERT_EQUAL_UINT16(250u, fd->line_len);
    TEST_ASSERT_EQUAL_MEMORY(line, fd->line, 250u);
    TEST_ASSERT_EQUAL_UINT8(6u, fd->ssid_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ssid, fd->ssid, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_bssid, fd->bssid, 6u);
    TEST_ASSERT_EQUAL_CHAR('\0', fd->line[250]);

    /* Single-chunk handshake finding. */
    uint8_t hsline[120];
    memset(hsline, 'Z', sizeof hsline);
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 0u, 1u, (uint8_t)NODE_PMKID_KIND_HS,
                          (uint16_t)sizeof hsline, k_ssid, 6u, k_bssid, hsline,
                          (uint8_t)sizeof hsline);
    push_frame(frame, n, k_node1, -50, true, 400000u);
    TEST_ASSERT_EQUAL_UINT8(2u, s_link.pmkid.count);
    TEST_ASSERT_EQUAL_UINT8(NODE_PMKID_KIND_HS, s_link.pmkid.findings[1].kind);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)sizeof hsline, s_link.pmkid.findings[1].line_len);

    /* PMKID_DONE: counters and completion. */
    n = make_pmkid_done_frame(frame, sizeof frame, 1u, seq, 500u, 17u, 1u, 1u,
                              (uint8_t)NODE_PMKID_DONE_COMPLETED);
    push_frame(frame, n, k_node1, -50, true, 500000u);
    TEST_ASSERT_FALSE(node_link_busy(&s_link));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_DONE, s_link.stop_reason);
    TEST_ASSERT_TRUE(s_link.has_pmkid_done);
    TEST_ASSERT_EQUAL_UINT32(500u, s_link.pmkid_done.rx_frames);
    TEST_ASSERT_EQUAL_UINT32(17u, s_link.pmkid_done.eapol_frames);
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.pmkid_done.pmkid_count);
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.pmkid_done.hs_count);
    TEST_ASSERT_EQUAL_STRING("pmkid running", node_link_state_str(NODE_LINK_STATE_PMKID_RUNNING));

    /* ERROR(BUSY) on START maps to AKN_ERR_BUSY. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_error(frame, sizeof frame, 1u, s_link.seq, NODE_ERR_BUSY);
    push_frame(frame, n, k_node1, -50, true, 1000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, s_link.last_err);
    TEST_ASSERT_EQUAL_UINT16(NODE_ERR_BUSY, s_link.node_error);
}

static void test_pmkid_stop_errors_and_limits(void)
{
    node_link_pmkid_cfg_t cfg = {.channel = 1u, .duration_s = 5u};
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    static const uint8_t k_ssid[3] = {'l', 'a', 'b'};
    uint8_t data[200];
    memset(data, 'p', sizeof data);

    /* User stop: PMKID_STOP with a new seq, DONE echoes the stop seq. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    size_t n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_stop(&s_link, 100000u));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_PMKID_STOP, s_link.state);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PMKID_STOP, decode_sent(1u).type);
    n = make_pmkid_done_frame(frame, sizeof frame, 1u, s_link.seq, 10u, 2u, 0u, 0u,
                              (uint8_t)NODE_PMKID_DONE_STOPPED);
    push_frame(frame, n, k_node1, -50, true, 200000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_USER, s_link.stop_reason);

    /* Stop answered NOT_RUNNING (node already finished): auto-stop. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_stop(&s_link, 1000u));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_STOP, NODE_ERR_NOT_RUNNING);
    push_frame(frame, n, k_node1, -50, true, 2000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_AUTO_STOP, s_link.stop_reason);
    TEST_ASSERT_TRUE(s_link.pmkid_auto_stopped);

    /* Out-of-order chunk (index 1 first) is an error. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    uint16_t seq = s_link.seq;
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 1u, 2u, (uint8_t)NODE_PMKID_KIND_PMKID, 10u,
                          k_ssid, 3u, k_bssid, data, 5u);
    push_frame(frame, n, k_node1, -50, true, 1u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, s_link.last_err);

    /* Missing chunk: idx jumps 0 -> 2 of 3. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    seq = s_link.seq;
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 0u, 3u, (uint8_t)NODE_PMKID_KIND_PMKID, 15u,
                          k_ssid, 3u, k_bssid, data, 5u);
    push_frame(frame, n, k_node1, -50, true, 1u);
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 2u, 3u, (uint8_t)NODE_PMKID_KIND_PMKID, 15u,
                          k_ssid, 3u, k_bssid, data, 5u);
    push_frame(frame, n, k_node1, -50, true, 2u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, s_link.last_err);

    /* Overlapping chunk (duplicate index 0) is an error. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    seq = s_link.seq;
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 0u, 2u, (uint8_t)NODE_PMKID_KIND_PMKID, 10u,
                          k_ssid, 3u, k_bssid, data, 5u);
    push_frame(frame, n, k_node1, -50, true, 1u);
    push_frame(frame, n, k_node1, -50, true, 2u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);

    /* Chunk header mismatch (different SSID) is an error. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    seq = s_link.seq;
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 0u, 2u, (uint8_t)NODE_PMKID_KIND_PMKID, 10u,
                          k_ssid, 3u, k_bssid, data, 5u);
    push_frame(frame, n, k_node1, -50, true, 1u);
    static const uint8_t k_ssid2[3] = {'x', 'y', 'z'};
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 1u, 2u, (uint8_t)NODE_PMKID_KIND_PMKID, 10u,
                          k_ssid2, 3u, k_bssid, data, 5u);
    push_frame(frame, n, k_node1, -50, true, 2u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);

    /* DONE while a finding is incomplete is an error (missing chunk). */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    seq = s_link.seq;
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 0u, 2u, (uint8_t)NODE_PMKID_KIND_PMKID, 10u,
                          k_ssid, 3u, k_bssid, data, 5u);
    push_frame(frame, n, k_node1, -50, true, 1u);
    n = make_pmkid_done_frame(frame, sizeof frame, 1u, seq, 1u, 1u, 0u, 0u,
                              (uint8_t)NODE_PMKID_DONE_COMPLETED);
    push_frame(frame, n, k_node1, -50, true, 2u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);

    /* More than 16 findings overflows into an error. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    seq = s_link.seq;
    for (uint8_t i = 0u; i < NODE_LINK_PMKID_MAX_FINDINGS; i++) {
        n = make_pmkid_result(frame, sizeof frame, 1u, seq, 0u, 1u,
                              (uint8_t)NODE_PMKID_KIND_PMKID, 5u, k_ssid, 3u, k_bssid, data, 5u);
        push_frame(frame, n, k_node1, -50, true, (uint64_t)(i + 1u));
    }
    TEST_ASSERT_EQUAL_UINT8(NODE_LINK_PMKID_MAX_FINDINGS, s_link.pmkid.count);
    n = make_pmkid_result(frame, sizeof frame, 1u, seq, 0u, 1u, (uint8_t)NODE_PMKID_KIND_PMKID, 5u,
                          k_ssid, 3u, k_bssid, data, 5u);
    push_frame(frame, n, k_node1, -50, true, 100u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);

    /* Duration + margin timeout when no DONE arrives. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 1000u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 2000000u);
    node_link_tick(&s_link, 2000000u + 7999999u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    node_link_tick(&s_link, 2000000u + 8000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_TIMEOUT, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_TIMEOUT, s_link.stop_reason);

    /* Local stop while running aborts without sending a frame. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_pmkid_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_PMKID_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 1u));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ABORTED, s_link.done);
    TEST_ASSERT_EQUAL_size_t(1u, s_cap.count);
    TEST_ASSERT_EQUAL_STRING("pmkid start", node_link_state_str(NODE_LINK_STATE_PMKID_START));
    TEST_ASSERT_EQUAL_STRING("pmkid stop", node_link_state_str(NODE_LINK_STATE_PMKID_STOP));
}

static void fill_ble_dev(node_ble_device_t *d, uint8_t seed)
{
    memset(d, 0, sizeof(*d));
    d->addr[0] = 0x02u;
    d->addr[5] = seed;
    d->addr_type = 1u;
    d->rssi = (int8_t)(-40 - (int)seed);
    d->adv_len = 4u;
    d->adv[0] = 2u;
    d->adv[1] = 1u;
    d->adv[2] = 6u;
    d->adv[3] = seed;
}

static size_t make_ble_scan_chunk(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq,
                                  uint8_t idx, uint8_t total, const node_ble_device_t *devs,
                                  uint8_t count)
{
    node_ble_scan_result_t res;
    memset(&res, 0, sizeof(res));
    res.chunk_idx = idx;
    res.chunk_total = total;
    res.count = count;
    for (uint8_t i = 0u; i < count && i < NODE_PROTO_BLE_SCAN_CHUNK_RECORDS; i++) {
        res.devices[i] = devs[i];
    }
    return node_encode_ble_scan_result(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, &res);
}

static void test_ble_scan_chunks_window_and_errors(void)
{
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_ble_scan(&s_link, 0u, 1u, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_ble_scan(&s_link, 0u, 1u, 6u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_scan(&s_link, 0u, 1u, 3u));
    TEST_ASSERT_EQUAL_size_t(1u, s_cap.count);
    node_frame_t f = decode_sent(0u);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BLE_SCAN_REQ, f.type);
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_VERSION_V2, f.version);
    TEST_ASSERT_EQUAL_UINT16(1u, f.node_id);
    node_ble_scan_req_t req;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ble_scan_req(&f, &req));
    TEST_ASSERT_EQUAL_UINT8(3u, req.duration_s);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, node_link_ble_scan(&s_link, 0u, 1u, 2u));

    node_ble_device_t devs[6];
    fill_ble_dev(&devs[0], 1u);
    fill_ble_dev(&devs[1], 2u);
    fill_ble_dev(&devs[2], 3u);
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = make_ble_scan_chunk(frame, sizeof frame, 1u, s_link.seq, 0u, 2u, devs, 2u);
    push_frame(frame, n, k_node1, -50, true, 1000000u);
    TEST_ASSERT_EQUAL_UINT8(2u, s_link.ble_scan.count);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    n = make_ble_scan_chunk(frame, sizeof frame, 1u, s_link.seq, 1u, 2u, &devs[2], 1u);
    push_frame(frame, n, k_node1, -50, true, 1500000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_DONE, s_link.stop_reason);
    TEST_ASSERT_EQUAL_UINT8(3u, s_link.ble_scan.count);
    TEST_ASSERT_TRUE(s_link.ble_scan.complete);
    TEST_ASSERT_EQUAL_UINT8(2u, s_link.ble_scan.chunks_received);
    TEST_ASSERT_EQUAL_UINT8(3u, s_link.ble_scan.devices[2].adv[3]);
    TEST_ASSERT_EQUAL_INT8(-43, s_link.ble_scan.devices[2].rssi);

    /* Duplicate chunk is an error. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_scan(&s_link, 0u, 1u, 2u));
    n = make_ble_scan_chunk(frame, sizeof frame, 1u, s_link.seq, 0u, 2u, devs, 1u);
    push_frame(frame, n, k_node1, -50, true, 0u);
    push_frame(frame, n, k_node1, -50, true, 1u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, s_link.last_err);

    /* Missing chunk times out at the 6 s window. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_scan(&s_link, 1000u, 1u, 3u));
    n = make_ble_scan_chunk(frame, sizeof frame, 1u, s_link.seq, 0u, 2u, devs, 1u);
    push_frame(frame, n, k_node1, -50, true, 2000000u);
    node_link_tick(&s_link, 1000u + 5999999u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    node_link_tick(&s_link, 1000u + 6000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_TIMEOUT, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_TIMEOUT, s_link.stop_reason);

    /* More than 24 assembled devices is an error. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_scan(&s_link, 0u, 1u, 1u));
    for (uint8_t c = 0u; c < 4u; c++) {
        n = make_ble_scan_chunk(frame, sizeof frame, 1u, s_link.seq, c, 5u, devs, 6u);
        push_frame(frame, n, k_node1, -50, true, 0u);
    }
    TEST_ASSERT_EQUAL_UINT8(24u, s_link.ble_scan.count);
    n = make_ble_scan_chunk(frame, sizeof frame, 1u, s_link.seq, 4u, 5u, devs, 1u);
    push_frame(frame, n, k_node1, -50, true, 0u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
}

static void test_ble_adv_start_stop_autostop_and_errors(void)
{
    node_link_ble_adv_cfg_t cfg = {.channel = 0u, .mode = (uint8_t)NODE_BLE_ADV_FLOOD,
                                   .interval_ms = 250u, .duration_s = 10u};
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_validate_ble_adv(&cfg));
    node_link_ble_adv_cfg_t bad = cfg;
    bad.channel = 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ble_adv(&bad));
    bad = cfg;
    bad.mode = 6u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ble_adv(&bad));
    bad = cfg;
    bad.interval_ms = 99u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ble_adv(&bad));
    bad = cfg;
    bad.duration_s = 61u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ble_adv(&bad));

    reset();
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_link_ble_adv_start(&s_link, 0u, 1u, &bad));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_adv_start(&s_link, 0u, 1u, &cfg));
    TEST_ASSERT_EQUAL_size_t(1u, s_cap.count);
    node_frame_t f = decode_sent(0u);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BLE_ADV_START, f.type);
    node_ble_adv_start_t req;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ble_adv_start(&f, &req));
    TEST_ASSERT_EQUAL_UINT16(250u, req.interval_ms);
    TEST_ASSERT_EQUAL_UINT8(10u, req.duration_s);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, node_link_ble_adv_stop(&s_link, 0u));
    /* BUSY error from the node maps to AKN_ERR_BUSY and finishes the op. */
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = make_error(frame, sizeof frame, 1u, s_link.seq, NODE_ERR_BUSY);
    push_frame(frame, n, k_node1, -50, true, 1000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, s_link.last_err);
    TEST_ASSERT_EQUAL_UINT16(NODE_ERR_BUSY, s_link.node_error);

    /* Start ACK -> active; requested duration elapsed sends BLE_ADV_STOP. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_adv_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_BLE_ADV_ACTIVE, s_link.state);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_NONE, s_link.done);
    node_link_tick(&s_link, 100000u + 9999999u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_BLE_ADV_ACTIVE, s_link.state);
    node_link_tick(&s_link, 100000u + 10000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_BLE_ADV_STOP, s_link.state);
    TEST_ASSERT_EQUAL_size_t(2u, s_cap.count);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BLE_ADV_STOP, decode_sent(1u).type);
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_STOP, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 100000u + 10000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_DURATION, s_link.stop_reason);
    TEST_ASSERT_FALSE(s_link.ble_adv_auto_stopped);

    /* User stop: active -> BLE_ADV_STOP -> ACK NONE -> STOP_USER. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_adv_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_adv_stop(&s_link, 500000u));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BLE_ADV_STOP, decode_sent(1u).type);
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_STOP, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 500000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_USER, s_link.stop_reason);

    /* Node auto-stop (NOT_RUNNING) is reported as auto-stop. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_adv_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_adv_stop(&s_link, 1000u));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_STOP, NODE_ERR_NOT_RUNNING);
    push_frame(frame, n, k_node1, -50, true, 1000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_AUTO_STOP, s_link.stop_reason);
    TEST_ASSERT_TRUE(s_link.ble_adv_auto_stopped);

    /* 60 s request: no stop frame, local 60 s deadline finishes auto-stop. */
    cfg.duration_s = 60u;
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_adv_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    node_link_tick(&s_link, 59999999u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STATE_BLE_ADV_ACTIVE, s_link.state);
    node_link_tick(&s_link, 60000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_AUTO_STOP, s_link.stop_reason);
    TEST_ASSERT_TRUE(s_link.ble_adv_auto_stopped);
    TEST_ASSERT_EQUAL_size_t(1u, s_cap.count);
    /* Late ACK while active is counted, not accepted. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ble_adv_start(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 0u);
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_BLE_ADV_START, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -50, true, 1u);
    TEST_ASSERT_EQUAL_UINT32(1u, s_link.late_replies);
    TEST_ASSERT_EQUAL_STRING("ble scan", node_link_state_str(NODE_LINK_STATE_BLE_SCAN));
    TEST_ASSERT_EQUAL_STRING("ble adv active", node_link_state_str(NODE_LINK_STATE_BLE_ADV_ACTIVE));
}

static size_t make_nfc_chunk(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq,
                             uint8_t idx, uint8_t total, uint16_t total_len, const uint8_t *data,
                             uint8_t data_len)
{
    node_nfc_result_t r;
    memset(&r, 0, sizeof r);
    r.chunk_idx = idx;
    r.chunk_total = total;
    r.total_len = total_len;
    r.data_len = data_len;
    memcpy(r.data, data, data_len);
    return node_encode_nfc_result(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, &r);
}

static size_t make_ir_capture_result(uint8_t *out, size_t cap, uint16_t node_id, uint16_t seq,
                                     const node_ir_capture_result_t *res)
{
    return node_encode_ir_capture_result(out, cap, NODE_PROTO_FLAG_REPLY, node_id, seq, res);
}

static void test_nfc_read_chunks_no_tag_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;

    reset();
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_nfc_read(&s_link, 0u, 1u, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_nfc_read(&s_link, 0u, 1u, 6u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_nfc_read(&s_link, 0u, 0u, 2u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_nfc_read(&s_link, 0u, 1u, 2u));
    TEST_ASSERT_EQUAL_size_t(1u, s_cap.count);
    f = decode_sent(0u);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_NFC_REQ, f.type);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION, f.version);
    node_nfc_req_t req;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_nfc_req(&f, &req));
    TEST_ASSERT_EQUAL_UINT8(2u, req.timeout_s);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, node_link_nfc_read(&s_link, 0u, 1u, 2u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, node_link_ping(&s_link, 0u, 1u));
    TEST_ASSERT_EQUAL_STRING("nfc", node_link_state_str(s_link.state));

    /* A 7-byte UID record split across two chunks (strict in-order assembly). */
    node_nfc_tag_t tag;
    memset(&tag, 0, sizeof tag);
    tag.found = 1u;
    tag.uid_len = 7u;
    static const uint8_t uid[7] = {0x04u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u, 0x66u};
    memcpy(tag.uid, uid, 7u);
    tag.atqa = 0x0044u;
    tag.sak = 0x00u;
    tag.type = (uint8_t)NODE_NFC_TYPE_NTAG215;
    uint8_t rec[NODE_PROTO_NFC_RECORD_MAX];
    size_t rec_len = node_nfc_record_encode(&tag, rec);
    TEST_ASSERT_EQUAL_UINT32(13u, (uint32_t)rec_len);
    size_t n = make_nfc_chunk(frame, sizeof frame, 1u, s_link.seq, 0u, 2u, (uint16_t)rec_len, rec,
                              5u);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.nfc_chunks_received);
    /* Wrong next index (duplicate 0) is an error. */
    push_frame(frame, n, k_node1, -40, true, 110000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, s_link.last_err);

    /* Fresh read: chunks 0 then 1 complete the tag. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_nfc_read(&s_link, 0u, 1u, 3u));
    n = make_nfc_chunk(frame, sizeof frame, 1u, s_link.seq, 0u, 2u, (uint16_t)rec_len, rec, 5u);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    n = make_nfc_chunk(frame, sizeof frame, 1u, s_link.seq, 1u, 2u, (uint16_t)rec_len, rec + 5u,
                       (uint8_t)(rec_len - 5u));
    push_frame(frame, n, k_node1, -40, true, 200000u);
    TEST_ASSERT_FALSE(node_link_busy(&s_link));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_TRUE(s_link.has_nfc_tag);
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.nfc_tag.found);
    TEST_ASSERT_EQUAL_UINT8(7u, s_link.nfc_tag.uid_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(uid, s_link.nfc_tag.uid, 7u);
    TEST_ASSERT_EQUAL_HEX16(0x0044u, s_link.nfc_tag.atqa);
    TEST_ASSERT_EQUAL_UINT8(0x00u, s_link.nfc_tag.sak);
    TEST_ASSERT_EQUAL_UINT8(NODE_NFC_TYPE_NTAG215, s_link.nfc_tag.type);
    TEST_ASSERT_EQUAL_UINT8(1u, s_link.nfc_records);

    /* No-tag reply: DONE_OK with found = 0. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_nfc_read(&s_link, 0u, 1u, 1u));
    node_nfc_tag_t none;
    memset(&none, 0, sizeof none);
    rec_len = node_nfc_record_encode(&none, rec);
    n = make_nfc_chunk(frame, sizeof frame, 1u, s_link.seq, 0u, 1u, (uint16_t)rec_len, rec,
                       (uint8_t)rec_len);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_TRUE(s_link.has_nfc_tag);
    TEST_ASSERT_EQUAL_UINT8(0u, s_link.nfc_tag.found);

    /* Header mismatch between chunks is an error. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_nfc_read(&s_link, 0u, 1u, 2u));
    n = make_nfc_chunk(frame, sizeof frame, 1u, s_link.seq, 0u, 2u, (uint16_t)rec_len, rec, 5u);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    n = make_nfc_chunk(frame, sizeof frame, 1u, s_link.seq, 1u, 2u, (uint16_t)rec_len + 1u, rec,
                       4u);
    push_frame(frame, n, k_node1, -40, true, 110000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);

    /* A mutilated record (found 0 with a UID) is refused after reassembly. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_nfc_read(&s_link, 0u, 1u, 2u));
    uint8_t bad_rec[6] = {0x00u, 0x01u, 0xAAu, 0x00u, 0x00u, 0x00u};
    n = make_nfc_chunk(frame, sizeof frame, 1u, s_link.seq, 0u, 1u, 7u, bad_rec, 6u);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);

    /* ERROR(BUSY) maps to AKN_ERR_BUSY; timeout uses request + margin. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_nfc_read(&s_link, 0u, 1u, 5u));
    n = make_error(frame, sizeof frame, 1u, s_link.seq, NODE_ERR_BUSY);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_UINT16(NODE_ERR_BUSY, s_link.node_error);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, s_link.last_err);

    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_nfc_read(&s_link, 0u, 1u, 2u));
    node_link_tick(&s_link, 2999999u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    node_link_tick(&s_link, 3000000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_TIMEOUT, s_link.done);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_STOP_TIMEOUT, s_link.stop_reason);
}

static void test_ir_capture_and_send_flow(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;

    /* Send config validation. */
    node_link_ir_send_cfg_t cfg = {.protocol = NODE_PROTO_IR_PROTO_NEC,
                                   .flags = 0u,
                                   .address = 0x10u,
                                   .command = 0x12u,
                                   .repeats = 1u};
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_validate_ir_send(&cfg));
    node_link_ir_send_cfg_t bad = cfg;
    bad.protocol = NODE_PROTO_IR_PROTO_RAW;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ir_send(&bad));
    bad = cfg;
    bad.repeats = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ir_send(&bad));
    bad = cfg;
    bad.repeats = 4u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ir_send(&bad));
    bad = cfg;
    bad.address = 0x100u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ir_send(&bad));
    bad = cfg;
    bad.flags = 0x02u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_validate_ir_send(&bad));

    /* Capture bounds and round-trip. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_ir_capture(&s_link, 0u, 1u, 1u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_ir_capture(&s_link, 0u, 1u, 11u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_ir_capture(&s_link, 0u, 0u, 3u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ir_capture(&s_link, 0u, 1u, 2u));
    TEST_ASSERT_EQUAL_size_t(1u, s_cap.count);
    f = decode_sent(0u);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_IR_CAPTURE_REQ, f.type);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION, f.version);
    node_ir_capture_req_t creq;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ir_capture_req(&f, &creq));
    TEST_ASSERT_EQUAL_UINT8(2u, creq.duration_s);
    TEST_ASSERT_EQUAL_STRING("ir capture", node_link_state_str(s_link.state));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, node_link_ir_capture(&s_link, 0u, 1u, 2u));

    node_ir_capture_result_t res;
    memset(&res, 0, sizeof res);
    res.protocol = NODE_PROTO_IR_PROTO_NEC;
    res.flags = 0u;
    res.addr_bits = 8u;
    res.cmd_bits = 8u;
    res.address = 0x10u;
    res.command = 0x12u;
    res.raw_count = 68u;
    static const char line[] = "NEC addr=0x0010 cmd=0x012";
    res.line_len = (uint8_t)(sizeof line - 1u);
    memcpy(res.line, line, res.line_len);
    size_t n = make_ir_capture_result(frame, sizeof frame, 1u, s_link.seq, &res);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_FALSE(node_link_busy(&s_link));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_TRUE(s_link.has_ir_capture);
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_IR_PROTO_NEC, s_link.ir_capture.protocol);
    TEST_ASSERT_EQUAL_UINT16(0x10u, s_link.ir_capture.address);
    TEST_ASSERT_EQUAL_UINT16(0x12u, s_link.ir_capture.command);
    TEST_ASSERT_EQUAL_UINT16(68u, s_link.ir_capture.raw_count);
    TEST_ASSERT_EQUAL_UINT8(res.line_len, s_link.ir_capture.line_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(line, s_link.ir_capture.line, res.line_len);

    /* Capture timeout: duration 10 s + 1.5 s margin. */
    reset();
    cfg.repeats = 2u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ir_capture(&s_link, 0u, 1u, 10u));
    node_link_tick(&s_link, 11499999u);
    TEST_ASSERT_TRUE(node_link_busy(&s_link));
    node_link_tick(&s_link, 11500000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_TIMEOUT, s_link.done);

    /* IR send: OK ACK, BUSY status, ERROR frame, timeout. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_ir_send(&s_link, 0u, 1u, &bad));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_link_ir_send(&s_link, 0u, 0u, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ir_send(&s_link, 0u, 1u, &cfg));
    f = decode_sent(0u);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_IR_SEND_REQ, f.type);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION, f.version);
    node_ir_send_req_t sreq;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ir_send_req(&f, &sreq));
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_IR_PROTO_NEC, sreq.protocol);
    TEST_ASSERT_EQUAL_UINT16(0x10u, sreq.address);
    TEST_ASSERT_EQUAL_UINT16(0x12u, sreq.command);
    TEST_ASSERT_EQUAL_UINT8(2u, sreq.repeats);
    TEST_ASSERT_EQUAL_STRING("ir send", node_link_state_str(s_link.state));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_IR_SEND_REQ, NODE_ERR_NONE);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_OK, s_link.done);
    TEST_ASSERT_TRUE(s_link.ir_sent);

    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ir_send(&s_link, 0u, 1u, &cfg));
    n = make_ack(frame, sizeof frame, 1u, s_link.seq, NODE_MSG_IR_SEND_REQ, NODE_ERR_BUSY);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_UINT16(NODE_ERR_BUSY, s_link.node_error);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_BUSY, s_link.last_err);
    TEST_ASSERT_FALSE(s_link.ir_sent);

    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ir_send(&s_link, 0u, 1u, &cfg));
    n = make_error(frame, sizeof frame, 1u, s_link.seq, NODE_ERR_RADIO);
    push_frame(frame, n, k_node1, -40, true, 100000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ERROR, s_link.done);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, s_link.last_err);

    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_ir_send(&s_link, 0u, 1u, &cfg));
    node_link_tick(&s_link, NODE_LINK_IR_SEND_TIMEOUT_MS * 1000u);
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_TIMEOUT, s_link.done);

    /* Local stop from NFC / IR states. */
    reset();
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_link_nfc_read(&s_link, 0u, 1u, 2u));
    TEST_ASSERT_TRUE(node_link_stop(&s_link, 1000u));
    TEST_ASSERT_EQUAL_INT(NODE_LINK_DONE_ABORTED, s_link.done);
    TEST_ASSERT_FALSE(node_link_busy(&s_link));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_discovery_broadcast_ping_and_pong_table);
    RUN_TEST(test_node_table_max_eight);
    RUN_TEST(test_ping_unicast_retry_and_late_duplicate_rejection);
    RUN_TEST(test_status_reply_error_and_mapping);
    RUN_TEST(test_scan_chunk_assembly_and_errors);
    RUN_TEST(test_deauth_bounds_done_and_timeout);
    RUN_TEST(test_beacon_start_stop_duration_autostop_and_errors);
    RUN_TEST(test_stop_from_every_state_and_labels);
    RUN_TEST(test_ble_scan_chunks_window_and_errors);
    RUN_TEST(test_ble_adv_start_stop_autostop_and_errors);
    RUN_TEST(test_pmkid_start_results_done_and_validation);
    RUN_TEST(test_pmkid_stop_errors_and_limits);
    RUN_TEST(test_nfc_read_chunks_no_tag_and_bounds);
    RUN_TEST(test_ir_capture_and_send_flow);
    return UNITY_END();
}
