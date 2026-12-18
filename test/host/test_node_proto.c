/*
 * test_node_proto.c — pure ESP-NOW helper-node protocol v1 (node_proto.h,
 * TASKS.md AKN-0029, ADR-0076). Host-only: CRC/frame vectors, every message
 * round-trip, strict bounds and corruption rejection.
 */
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "akn_err.h"
#include "node_proto.h"
#include "unity.h"

void setUp(void)
{}

void tearDown(void)
{}

static void fill_mac(uint8_t m[6], uint8_t first, uint8_t last)
{
    m[0] = first;
    for (size_t i = 1; i < 5u; i++) {
        m[i] = (uint8_t)(0x10u + (uint8_t)i);
    }
    m[5] = last;
}

static void corrupt_crc(uint8_t *frame, size_t len)
{
    frame[len - 1u] ^= 0x5Au;
}

static void test_crc_and_frame_vectors(void)
{
    const uint8_t vector[] = {'1', '2', '3', '4', '5', '6', '7', '8', '9'};
    TEST_ASSERT_EQUAL_HEX16(0x29B1u, node_crc16_ccitt(vector, sizeof(vector)));

    uint8_t frame[NODE_PROTO_MAX_FRAME];
    size_t n = node_encode_ping(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, 0x0102u, 0x0304u);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_HEX8(0x41u, frame[0]);
    TEST_ASSERT_EQUAL_HEX8(0x4Bu, frame[1]);
    TEST_ASSERT_EQUAL_HEX8(0x4Eu, frame[2]);
    TEST_ASSERT_EQUAL_HEX8(0x32u, frame[3]);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION, frame[4]);
    TEST_ASSERT_EQUAL_HEX8(NODE_MSG_PING, frame[5]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[6]);
    TEST_ASSERT_EQUAL_HEX8(0x01u, frame[7]);
    TEST_ASSERT_EQUAL_HEX8(0x02u, frame[8]);
    TEST_ASSERT_EQUAL_HEX8(0x03u, frame[9]);
    TEST_ASSERT_EQUAL_HEX8(0x04u, frame[10]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[11]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[12]);
    uint16_t crc = node_crc16_ccitt(frame, NODE_PROTO_HDR_LEN);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc >> 8), frame[13]);
    TEST_ASSERT_EQUAL_HEX8((uint8_t)(crc & 0xFFu), frame[14]);

    node_frame_t f;
    memset(&f, 0xFF, sizeof(f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_VERSION, f.version);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PING, f.type);
    TEST_ASSERT_EQUAL_UINT8(0x00u, f.flags);
    TEST_ASSERT_EQUAL_UINT16(0x0102u, f.node_id);
    TEST_ASSERT_EQUAL_UINT16(0x0304u, f.seq);
    TEST_ASSERT_EQUAL_UINT16(0u, f.payload_len);
    TEST_ASSERT_EQUAL_UINT32(250u, (uint32_t)NODE_PROTO_MAX_FRAME);
    TEST_ASSERT_EQUAL_UINT32(235u, (uint32_t)NODE_PROTO_MAX_PAYLOAD);
}

static void test_roundtrip_control_messages(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;

    node_pong_t pong_in = {.uptime_ms = 0x01020304u};
    size_t n = node_encode_pong(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, 7u, 9u, &pong_in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 4u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_pong_t pong_out = {0};
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_pong(&f, &pong_out));
    TEST_ASSERT_EQUAL_UINT32(0x01020304u, pong_out.uptime_ms);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_status(&f, &(node_status_t){0}));

    node_status_t st_in = {
        .uptime_ms = 123456u,
        .channel = 6u,
        .last_error = NODE_ERR_BUSY,
        .tx_ok = 10u,
        .tx_err = 2u,
    };
    n = node_encode_status(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, 7u, 10u, &st_in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 14u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_status_t st_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_status(&f, &st_out));
    TEST_ASSERT_EQUAL_UINT32(123456u, st_out.uptime_ms);
    TEST_ASSERT_EQUAL_UINT8(6u, st_out.channel);
    TEST_ASSERT_EQUAL_UINT8(NODE_ERR_BUSY, st_out.last_error);
    TEST_ASSERT_EQUAL_UINT32(10u, st_out.tx_ok);
    TEST_ASSERT_EQUAL_UINT32(2u, st_out.tx_err);
    TEST_ASSERT_EQUAL_UINT32(
        0u, node_encode_status(frame, sizeof(frame), 0u, 1u, 1u, &(node_status_t){.channel = 15u}));

    node_ack_t ack_in = {.acked_type = NODE_MSG_BEACON_START, .status = NODE_ERR_NONE};
    n = node_encode_ack(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, 1u, 11u, &ack_in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 2u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ack_t ack_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ack(&f, &ack_out));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BEACON_START, ack_out.acked_type);
    TEST_ASSERT_EQUAL_UINT8(NODE_ERR_NONE, ack_out.status);
    TEST_ASSERT_EQUAL_UINT32(
        0u, node_encode_ack(frame, sizeof(frame), 0u, 1u, 1u, &(node_ack_t){.acked_type = 0xFFu}));
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_encode_ack(frame, sizeof(frame), 0u, 1u, 1u,
                                             &(node_ack_t){.acked_type = NODE_MSG_ACK,
                                                           .status = NODE_ERR_NOT_RUNNING + 1u}));

    node_error_t err_in = {.code = NODE_ERR_BUSY};
    n = node_encode_error(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, 1u, 12u, &err_in);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_error_t err_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_error(&f, &err_out));
    TEST_ASSERT_EQUAL_UINT16(NODE_ERR_BUSY, err_out.code);
}

static void test_scan_result_roundtrip_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;

    node_scan_result_t in;
    memset(&in, 0, sizeof(in));
    in.chunk_idx = 1u;
    in.chunk_total = 2u;
    in.count = 6u;
    for (size_t i = 0; i < 6u; i++) {
        fill_mac(in.aps[i].bssid, (uint8_t)(0x02u + i), (uint8_t)(0xA0u + i));
        in.aps[i].channel = (uint8_t)(1u + i);
        in.aps[i].rssi = (int8_t)(-40 - (int)i);
        in.aps[i].flags = (i % 2u == 0u) ? NODE_SCAN_FLAG_PRIVACY : 0u;
        in.aps[i].ssid_len = 3u;
        memcpy(in.aps[i].ssid, "abc", 3u);
    }
    size_t n = node_encode_scan_result(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, 1u, 20u, &in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 3u + 6u * (10u + 3u) + NODE_PROTO_CRC_LEN,
                             (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_scan_result_t out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_scan_result(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(1u, out.chunk_idx);
    TEST_ASSERT_EQUAL_UINT8(2u, out.chunk_total);
    TEST_ASSERT_EQUAL_UINT8(6u, out.count);
    for (size_t i = 0; i < 6u; i++) {
        TEST_ASSERT_EQUAL_UINT8_ARRAY(in.aps[i].bssid, out.aps[i].bssid, 6u);
        TEST_ASSERT_EQUAL_UINT8(in.aps[i].channel, out.aps[i].channel);
        TEST_ASSERT_EQUAL_INT8(in.aps[i].rssi, out.aps[i].rssi);
        TEST_ASSERT_EQUAL_UINT8(in.aps[i].flags, out.aps[i].flags);
        TEST_ASSERT_EQUAL_UINT8(3u, out.aps[i].ssid_len);
        TEST_ASSERT_EQUAL_UINT8_ARRAY((const uint8_t *)"abc", out.aps[i].ssid, 3u);
    }

    /* Empty scan chunk: one chunk, zero records. */
    memset(&in, 0, sizeof(in));
    in.chunk_total = 1u;
    n = node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 21u, &in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 3u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_scan_result(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(0u, out.count);

    /* 6 records is the chunk limit. */
    memset(&in, 0, sizeof(in));
    in.chunk_total = 1u;
    in.count = 7u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in));

    /* chunk_idx >= chunk_total and total 0 are refused. */
    in.count = 1u;
    in.chunk_idx = 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in));
    in.chunk_idx = 0u;
    in.chunk_total = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in));

    /* 6 long SSIDs exceed the 235-octet payload; 5 fit and round-trip. */
    memset(&in, 0, sizeof(in));
    in.chunk_total = 1u;
    in.count = 6u;
    for (size_t i = 0; i < 6u; i++) {
        fill_mac(in.aps[i].bssid, (uint8_t)(0x02u + i), 0x01u);
        in.aps[i].channel = 6u;
        in.aps[i].rssi = -50;
        in.aps[i].ssid_len = NODE_PROTO_SSID_MAX;
        memset(in.aps[i].ssid, 'L', NODE_PROTO_SSID_MAX);
    }
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in));
    in.count = 5u;
    n = node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in);
    TEST_ASSERT_TRUE(n > 0u && n <= NODE_PROTO_MAX_FRAME);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_scan_result(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(5u, out.count);
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_SSID_MAX, out.aps[4].ssid_len);

    /* Invalid record fields refused. */
    in.count = 1u;
    in.aps[0].channel = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in));
    in.aps[0].channel = 6u;
    in.aps[0].flags = 0x02u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in));
    in.aps[0].flags = 0u;
    in.aps[0].ssid_len = NODE_PROTO_SSID_MAX + 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in));

    /* Decode rejects truncated and trailing data. */
    in.aps[0].ssid_len = 3u;
    memcpy(in.aps[0].ssid, "abc", 3u);
    n = node_encode_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    f.payload_len = (uint16_t)(f.payload_len - 1u);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_scan_result(&f, &out));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    f.payload_len = (uint16_t)(f.payload_len + 1u);
    f.payload[f.payload_len - 1u] = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_scan_result(&f, &out));
}

static void test_deauth_req_roundtrip_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    node_deauth_req_t in;
    memset(&in, 0, sizeof(in));
    fill_mac(in.bssid, 0x00u, 0x11u);
    fill_mac(in.client, 0x02u, 0x22u);
    in.broadcast = false;
    in.channel = 6u;
    in.reason = 7u;
    in.duration_ms = 1500u;
    in.interval_ms = 100u;

    size_t n = node_encode_deauth_req(frame, sizeof(frame), NODE_PROTO_FLAG_NONE, 1u, 30u, &in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 19u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_deauth_req_t out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_deauth_req(&f, &out));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.bssid, out.bssid, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.client, out.client, 6u);
    TEST_ASSERT_FALSE(out.broadcast);
    TEST_ASSERT_EQUAL_UINT8(6u, out.channel);
    TEST_ASSERT_EQUAL_UINT8(7u, out.reason);
    TEST_ASSERT_EQUAL_UINT16(1500u, out.duration_ms);
    TEST_ASSERT_EQUAL_UINT16(100u, out.interval_ms);

    /* Broadcast: client is ignored. */
    in.broadcast = true;
    memset(in.client, 0, sizeof(in.client));
    n = node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 31u, &in);
    TEST_ASSERT_TRUE(n > 0u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_deauth_req(&f, &out));
    TEST_ASSERT_TRUE(out.broadcast);

    /* Bounds. */
    in.broadcast = false;
    fill_mac(in.client, 0x02u, 0x22u);
    node_deauth_req_t bad = in;
    bad.duration_ms = 99u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad.duration_ms = 3001u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.interval_ms = 19u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad.interval_ms = 501u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad.channel = 15u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.reason = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    memset(bad.bssid, 0, 6u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    memset(bad.bssid, 0xFF, 6u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.bssid[0] = 0x03u; /* multicast bit set */
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    memcpy(bad.client, bad.bssid, 6u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    memset(bad.client, 0, 6u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &bad));

    /* Decode rejects a mutated flag bit and out-of-range values. */
    n = node_encode_deauth_req(frame, sizeof(frame), 0u, 1u, 1u, &in);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    f.payload[12] = 0x02u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_deauth_req(&f, &out));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    f.payload[15] = 0x00u;
    f.payload[16] = 0x63u; /* 99 ms */
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_deauth_req(&f, &out));
}

static void test_deauth_done_roundtrip(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    node_deauth_done_t in = {
        .sent = 25u,
        .tx_ok = 23u,
        .tx_err = 2u,
        .reason = NODE_DEAUTH_DONE_COMPLETED,
    };
    size_t n = node_encode_deauth_done(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, 1u, 33u, &in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 13u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_deauth_done_t out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_deauth_done(&f, &out));
    TEST_ASSERT_EQUAL_UINT32(25u, out.sent);
    TEST_ASSERT_EQUAL_UINT32(23u, out.tx_ok);
    TEST_ASSERT_EQUAL_UINT32(2u, out.tx_err);
    TEST_ASSERT_EQUAL_UINT8(NODE_DEAUTH_DONE_COMPLETED, out.reason);
    node_deauth_done_t bad = in;
    bad.reason = 3u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_deauth_done(frame, sizeof(frame), 0u, 1u, 1u, &bad));
}

static void test_beacon_start_roundtrip_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    node_beacon_start_t in;
    memset(&in, 0, sizeof(in));
    in.channel = 11u;
    in.interval_ms = 100u;
    in.ssid_count = 4u;
    const char *names[4] = {"lab-a", "", "12345678901234567890123456789012", "guest"};
    for (size_t i = 0; i < 4u; i++) {
        size_t len = strlen(names[i]);
        in.ssid_len[i] = (uint8_t)len;
        memcpy(in.ssids[i], names[i], len);
    }
    size_t n = node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 40u, &in);
    TEST_ASSERT_TRUE(n > 0u && n <= NODE_PROTO_MAX_FRAME);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_beacon_start_t out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_beacon_start(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(11u, out.channel);
    TEST_ASSERT_EQUAL_UINT16(100u, out.interval_ms);
    TEST_ASSERT_EQUAL_UINT8(4u, out.ssid_count);
    for (size_t i = 0; i < 4u; i++) {
        TEST_ASSERT_EQUAL_UINT8(in.ssid_len[i], out.ssid_len[i]);
        if (in.ssid_len[i] > 0u) {
            TEST_ASSERT_EQUAL_UINT8_ARRAY(in.ssids[i], out.ssids[i], in.ssid_len[i]);
        }
    }

    node_beacon_start_t bad = in;
    bad.ssid_count = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.ssid_count = 5u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.interval_ms = 19u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.interval_ms = 1001u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.channel = 15u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.ssid_len[0] = NODE_PROTO_SSID_MAX + 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));

    /* Decode rejects truncated and trailing payloads. */
    n = node_encode_beacon_start(frame, sizeof(frame), 0u, 1u, 1u, &in);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    f.payload_len = (uint16_t)(f.payload_len - 1u);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_beacon_start(&f, &out));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    f.payload_len = (uint16_t)(f.payload_len + 1u);
    f.payload[f.payload_len - 1u] = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_beacon_start(&f, &out));
}

static void test_frame_decode_rejects_corruption(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    size_t n = node_encode_ping(frame, sizeof(frame), 0u, 1u, 2u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));

    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(NULL, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n, NULL));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, 0u, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, NODE_PROTO_HDR_LEN, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_frame_decode(frame, NODE_PROTO_MAX_FRAME + 1u, &f));

    uint8_t copy[NODE_PROTO_MAX_FRAME];
    memcpy(copy, frame, n);
    copy[0] = 0x42u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(copy, n, &f));
    memcpy(copy, frame, n);
    copy[4] = 0x02u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(copy, n, &f));
    memcpy(copy, frame, n);
    copy[5] = 0x7Fu;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_NOT_SUPPORTED, node_frame_decode(copy, n, &f));
    memcpy(copy, frame, n);
    copy[5] = 0x00u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_NOT_SUPPORTED, node_frame_decode(copy, n, &f));
    memcpy(copy, frame, n);
    corrupt_crc(copy, n);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, node_frame_decode(copy, n, &f));
    memcpy(copy, frame, n);
    copy[11] = 0x00u;
    copy[12] = 0x01u; /* length says 1, buffer has 0 */
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(copy, n, &f));
    memcpy(copy, frame, n);
    copy[6] ^= 0x01u; /* header change without CRC update */
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, node_frame_decode(copy, n, &f));

    /* A trailing byte is a length mismatch. */
    memcpy(copy, frame, n);
    copy[n] = 0x00u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(copy, n + 1u, &f));
}

static void test_encode_capacity_and_empty_requests(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    size_t n = node_encode_ping(frame, sizeof(frame), 0u, 1u, 1u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ping(NULL, sizeof(frame), 0u, 1u, 1u));
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ping(frame, n - 1u, 0u, 1u, 1u));
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_frame_encode(frame, sizeof(frame), 0xFFu, 0u, 1u, 1u, NULL, 0u));
    TEST_ASSERT_EQUAL_UINT32(
        0u, node_frame_encode(frame, sizeof(frame), NODE_MSG_PING, 0u, 1u, 1u, NULL, 1u));
    uint8_t huge[NODE_PROTO_MAX_PAYLOAD + 1u] = {0};
    TEST_ASSERT_EQUAL_UINT32(
        0u, node_frame_encode(frame, sizeof(frame), NODE_MSG_PING, 0u, 1u, 1u, huge, sizeof(huge)));
    /* Max payload round-trips: 13 + 235 + 2 = 250. */
    n = node_frame_encode(frame, sizeof(frame), NODE_MSG_PING, 0u, 1u, 1u, huge,
                          NODE_PROTO_MAX_PAYLOAD);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_MAX_FRAME, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_UINT16(NODE_PROTO_MAX_PAYLOAD, f.payload_len);

    const uint8_t types[4] = {NODE_MSG_PING, NODE_MSG_STATUS_REQ, NODE_MSG_SCAN_REQ,
                              NODE_MSG_BEACON_STOP};
    for (size_t i = 0; i < 4u; i++) {
        n = 0u;
        switch (i) {
            case 0:
                n = node_encode_ping(frame, sizeof(frame), 0u, 1u, (uint16_t)(50u + i));
                break;
            case 1:
                n = node_encode_status_req(frame, sizeof(frame), 0u, 1u, (uint16_t)(50u + i));
                break;
            case 2:
                n = node_encode_scan_req(frame, sizeof(frame), 0u, 1u, (uint16_t)(50u + i));
                break;
            case 3:
                n = node_encode_beacon_stop(frame, sizeof(frame), 0u, 1u, (uint16_t)(50u + i));
                break;
            default:
                break;
        }
        TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + NODE_PROTO_CRC_LEN, (uint32_t)n);
        TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
        TEST_ASSERT_EQUAL_UINT8(types[i], f.type);
        TEST_ASSERT_EQUAL_UINT16((uint16_t)(50u + i), f.seq);
        TEST_ASSERT_EQUAL_UINT16(0u, f.payload_len);
    }
    TEST_ASSERT_EQUAL_STRING("ping", node_msg_type_str(NODE_MSG_PING));
    TEST_ASSERT_EQUAL_STRING("pong", node_msg_type_str(NODE_MSG_PONG));
    TEST_ASSERT_EQUAL_STRING("status_req", node_msg_type_str(NODE_MSG_STATUS_REQ));
    TEST_ASSERT_EQUAL_STRING("status", node_msg_type_str(NODE_MSG_STATUS));
    TEST_ASSERT_EQUAL_STRING("scan_req", node_msg_type_str(NODE_MSG_SCAN_REQ));
    TEST_ASSERT_EQUAL_STRING("scan_result", node_msg_type_str(NODE_MSG_SCAN_RESULT));
    TEST_ASSERT_EQUAL_STRING("deauth_req", node_msg_type_str(NODE_MSG_DEAUTH_REQ));
    TEST_ASSERT_EQUAL_STRING("deauth_done", node_msg_type_str(NODE_MSG_DEAUTH_DONE));
    TEST_ASSERT_EQUAL_STRING("beacon_start", node_msg_type_str(NODE_MSG_BEACON_START));
    TEST_ASSERT_EQUAL_STRING("beacon_stop", node_msg_type_str(NODE_MSG_BEACON_STOP));
    TEST_ASSERT_EQUAL_STRING("ack", node_msg_type_str(NODE_MSG_ACK));
    TEST_ASSERT_EQUAL_STRING("error", node_msg_type_str(NODE_MSG_ERROR));
    TEST_ASSERT_EQUAL_STRING("unknown", node_msg_type_str(0x7Fu));
    TEST_ASSERT_FALSE(node_msg_type_valid(0u));
    TEST_ASSERT_TRUE(node_msg_type_valid(NODE_MSG_ERROR));
    TEST_ASSERT_FALSE(node_msg_type_valid(NODE_MSG_ERROR + 1u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc_and_frame_vectors);
    RUN_TEST(test_roundtrip_control_messages);
    RUN_TEST(test_scan_result_roundtrip_and_bounds);
    RUN_TEST(test_deauth_req_roundtrip_and_bounds);
    RUN_TEST(test_deauth_done_roundtrip);
    RUN_TEST(test_beacon_start_roundtrip_and_bounds);
    RUN_TEST(test_frame_decode_rejects_corruption);
    RUN_TEST(test_encode_capacity_and_empty_requests);
    return UNITY_END();
}
