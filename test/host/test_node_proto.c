/*
 * test_node_proto.c — pure ESP-NOW helper-node protocol v1/v2 (node_proto.h,
 * TASKS.md AKN-0029/AKN-0031, ADR-0076/ADR-0078). Host-only: CRC/frame
 * vectors, every message round-trip, strict bounds, version compatibility and
 * corruption rejection.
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
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V1, frame[4]);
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
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_VERSION_V1, f.version);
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
    copy[4] = 0x04u;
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
    TEST_ASSERT_EQUAL_STRING("ble_scan_req", node_msg_type_str(NODE_MSG_BLE_SCAN_REQ));
    TEST_ASSERT_EQUAL_STRING("ble_scan_result", node_msg_type_str(NODE_MSG_BLE_SCAN_RESULT));
    TEST_ASSERT_EQUAL_STRING("ble_adv_start", node_msg_type_str(NODE_MSG_BLE_ADV_START));
    TEST_ASSERT_EQUAL_STRING("ble_adv_stop", node_msg_type_str(NODE_MSG_BLE_ADV_STOP));
    TEST_ASSERT_EQUAL_STRING("unknown", node_msg_type_str(0x7Fu));
    TEST_ASSERT_FALSE(node_msg_type_valid(0u));
    TEST_ASSERT_TRUE(node_msg_type_valid(NODE_MSG_ERROR));
    TEST_ASSERT_TRUE(node_msg_type_valid(NODE_MSG_BLE_ADV_STOP));
    TEST_ASSERT_TRUE(node_msg_type_valid(NODE_MSG_PMKID_DONE));
    TEST_ASSERT_FALSE(node_msg_type_valid(NODE_MSG_IR_SEND_REQ + 1u));
}

static void fill_ble_dev(node_ble_device_t *d, uint8_t seed, uint8_t adv_len)
{
    memset(d, 0, sizeof(*d));
    d->addr[0] = 0x02u;
    d->addr[5] = seed;
    d->addr_type = (uint8_t)(seed % 2u);
    d->rssi = (int8_t)(-30 - (int)seed);
    d->adv_len = adv_len;
    for (uint8_t i = 0u; i < adv_len; i++) {
        d->adv[i] = (uint8_t)(seed + i);
    }
}

static void test_ble_scan_req_roundtrip_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    node_ble_scan_req_t in = {.duration_s = 3u};
    size_t n = node_encode_ble_scan_req(frame, sizeof(frame), 0u, 1u, 77u, &in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 1u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BLE_SCAN_REQ, f.type);
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_VERSION_V2, f.version);
    node_ble_scan_req_t out = {0};
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ble_scan_req(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(3u, out.duration_s);
    /* Wrong type for the decoder. */
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_scan_result(&f, &(node_ble_scan_result_t){0}));
    /* Out-of-range durations refused at encode and decode. */
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_scan_req(frame, sizeof(frame), 0u, 1u, 1u,
                                                          &(node_ble_scan_req_t){.duration_s = 0u}));
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_scan_req(frame, sizeof(frame), 0u, 1u, 1u,
                                                          &(node_ble_scan_req_t){.duration_s = 6u}));
    uint8_t raw1[1] = {9u};
    n = node_frame_encode(frame, sizeof(frame), NODE_MSG_BLE_SCAN_REQ, 0u, 1u, 9u, raw1, 1u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_scan_req(&f, &(node_ble_scan_req_t){0}));
    /* Empty and two-byte payloads refused. */
    n = node_encode_ble_adv_stop(frame, sizeof(frame), 0u, 1u, 9u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_scan_req(&f, &(node_ble_scan_req_t){0}));
    uint8_t raw2[2] = {1u, 1u};
    n = node_frame_encode(frame, sizeof(frame), NODE_MSG_BLE_SCAN_REQ, 0u, 1u, 9u, raw2, 2u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_scan_req(&f, &(node_ble_scan_req_t){0}));
}

static void test_ble_scan_result_roundtrip_chunks_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    node_ble_scan_result_t in;
    memset(&in, 0, sizeof(in));
    in.chunk_idx = 1u;
    in.chunk_total = 3u;
    in.count = 2u;
    fill_ble_dev(&in.devices[0], 1u, 5u);
    fill_ble_dev(&in.devices[1], 2u, NODE_PROTO_BLE_ADV_DATA_MAX);
    size_t n = node_encode_ble_scan_result(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, 1u, 11u,
                                           &in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 3u + (9u + 5u) + (9u + 31u) + NODE_PROTO_CRC_LEN,
                             (uint32_t)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ble_scan_result_t out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ble_scan_result(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(1u, out.chunk_idx);
    TEST_ASSERT_EQUAL_UINT8(3u, out.chunk_total);
    TEST_ASSERT_EQUAL_UINT8(2u, out.count);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.devices[0].addr, out.devices[0].addr, 6u);
    TEST_ASSERT_EQUAL_UINT8(1u, out.devices[0].addr_type);
    TEST_ASSERT_EQUAL_INT8(in.devices[0].rssi, out.devices[0].rssi);
    TEST_ASSERT_EQUAL_UINT8(5u, out.devices[0].adv_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.devices[0].adv, out.devices[0].adv, 5u);
    TEST_ASSERT_EQUAL_UINT8(31u, out.devices[1].adv_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(in.devices[1].adv, out.devices[1].adv, 31u);

    /* Five 31-byte records fit (3 + 5*40 = 203); six do not (243 > 235). */
    node_ble_scan_result_t big;
    memset(&big, 0, sizeof(big));
    big.chunk_total = 1u;
    big.count = 5u;
    for (size_t i = 0u; i < 5u; i++) {
        fill_ble_dev(&big.devices[i], (uint8_t)(i + 1u), NODE_PROTO_BLE_ADV_DATA_MAX);
    }
    TEST_ASSERT_GREATER_THAN(0, (int)node_encode_ble_scan_result(frame, sizeof(frame), 0u, 1u, 1u,
                                                                 &big));
    fill_ble_dev(&big.devices[5], 9u, NODE_PROTO_BLE_ADV_DATA_MAX);
    big.count = NODE_PROTO_BLE_SCAN_CHUNK_RECORDS;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_scan_result(frame, sizeof(frame), 0u, 1u, 1u,
                                                             &big));
    /* Six short records fit one chunk. */
    memset(&big, 0, sizeof(big));
    big.chunk_total = 1u;
    big.count = NODE_PROTO_BLE_SCAN_CHUNK_RECORDS;
    for (size_t i = 0u; i < NODE_PROTO_BLE_SCAN_CHUNK_RECORDS; i++) {
        fill_ble_dev(&big.devices[i], (uint8_t)(i + 1u), 2u);
    }
    TEST_ASSERT_GREATER_THAN(0, (int)node_encode_ble_scan_result(frame, sizeof(frame), 0u, 1u, 1u,
                                                                 &big));
    /* Chunk counters, device addr_type and adv_len bounds. */
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_scan_result(
        frame, sizeof(frame), 0u, 1u, 1u, &(node_ble_scan_result_t){.chunk_total = 0u}));
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_scan_result(
        frame, sizeof(frame), 0u, 1u, 1u,
        &(node_ble_scan_result_t){.chunk_idx = 1u, .chunk_total = 1u}));
    TEST_ASSERT_EQUAL_UINT32(
        0u, node_encode_ble_scan_result(
                frame, sizeof(frame), 0u, 1u, 1u,
                &(node_ble_scan_result_t){.chunk_total = NODE_PROTO_BLE_SCAN_MAX_CHUNKS + 1u}));
    memset(&in, 0, sizeof(in));
    in.chunk_total = 1u;
    in.count = 1u;
    fill_ble_dev(&in.devices[0], 1u, 0u);
    in.devices[0].addr_type = (uint8_t)(NODE_PROTO_BLE_ADDR_TYPE_MAX + 1u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_scan_result(frame, sizeof(frame), 0u, 1u, 1u,
                                                             &in));
    fill_ble_dev(&in.devices[0], 1u, NODE_PROTO_BLE_ADV_DATA_MAX);
    in.devices[0].adv_len = (uint8_t)(NODE_PROTO_BLE_ADV_DATA_MAX + 1u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_scan_result(frame, sizeof(frame), 0u, 1u, 1u,
                                                             &in));
    in.count = (uint8_t)(NODE_PROTO_BLE_SCAN_CHUNK_RECORDS + 1u);
    fill_ble_dev(&in.devices[0], 1u, 2u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_scan_result(frame, sizeof(frame), 0u, 1u, 1u,
                                                             &in));

    /* Decode rejects a truncated payload, an over-long record and trailing bytes. */
    memset(&in, 0, sizeof(in));
    in.chunk_total = 1u;
    in.count = 1u;
    fill_ble_dev(&in.devices[0], 1u, 4u);
    n = node_encode_ble_scan_result(frame, sizeof(frame), 0u, 1u, 1u, &in);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    uint8_t bad[NODE_PROTO_MAX_FRAME];
    memcpy(bad, frame, n);
    bad[n - 1u] ^= 0x5Au;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, node_frame_decode(bad, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n - 1u, &f));
    /* Payload whose count claims a record that is not there. */
    uint8_t over[1 + 3 + 3 + 2 + 1] = {0u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u};
    over[2] = 2u; /* count = 2, only one record present */
    n = node_frame_encode(frame, sizeof(frame), NODE_MSG_BLE_SCAN_RESULT, 0u, 1u, 1u, over,
                          sizeof over);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_scan_result(&f, &(node_ble_scan_result_t){0}));
    /* adv_len > 31 inside raw payload refused. */
    uint8_t longrec[3 + 9 + 1] = {0u, 1u, 1u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 0u, 32u};
    n = node_frame_encode(frame, sizeof(frame), NODE_MSG_BLE_SCAN_RESULT, 0u, 1u, 1u, longrec,
                          sizeof longrec);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_scan_result(&f, &(node_ble_scan_result_t){0}));
}

static void test_ble_adv_start_roundtrip_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    node_ble_adv_start_t in = {
        .channel = NODE_PROTO_BLE_CHANNEL_38,
        .mode = (uint8_t)NODE_BLE_ADV_EDDYSTONE,
        .interval_ms = 1000u,
        .duration_s = 60u,
    };
    size_t n = node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 5u, &in);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 5u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ble_adv_start_t out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ble_adv_start(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(38u, out.channel);
    TEST_ASSERT_EQUAL_UINT8(NODE_BLE_ADV_EDDYSTONE, out.mode);
    TEST_ASSERT_EQUAL_UINT16(1000u, out.interval_ms);
    TEST_ASSERT_EQUAL_UINT8(60u, out.duration_s);
    /* Every channel/mode boundary: 0, 37, 38, 39 all accepted; 1..5 modes accepted. */
    node_ble_adv_start_t ok = {.channel = 0u, .mode = NODE_BLE_ADV_FLOOD,
                               .interval_ms = 100u, .duration_s = 5u};
    TEST_ASSERT_GREATER_THAN(0, (int)node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u,
                                                               &ok));
    ok.channel = NODE_PROTO_BLE_CHANNEL_37;
    ok.mode = NODE_BLE_ADV_NAME_SPOOF;
    TEST_ASSERT_GREATER_THAN(0, (int)node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u,
                                                               &ok));
    ok.channel = NODE_PROTO_BLE_CHANNEL_39;
    ok.mode = NODE_BLE_ADV_IBEACON;
    TEST_ASSERT_GREATER_THAN(0, (int)node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u,
                                                               &ok));
    ok.mode = NODE_BLE_ADV_UUID_SPAM;
    TEST_ASSERT_GREATER_THAN(0, (int)node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u,
                                                               &ok));
    static const uint8_t bad_channels[] = {1u, 36u, 40u, 255u};
    for (size_t i = 0u; i < sizeof bad_channels; i++) {
        node_ble_adv_start_t bad = in;
        bad.channel = bad_channels[i];
        TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u,
                                                               &bad));
    }
    node_ble_adv_start_t bad = in;
    bad.mode = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad.mode = 6u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.interval_ms = 99u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad.interval_ms = 1001u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad = in;
    bad.duration_s = 4u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    bad.duration_s = 61u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_adv_start(frame, sizeof(frame), 0u, 1u, 1u, &bad));
    /* Raw payload with invalid fields/length refused by decoder. */
    uint8_t raw[6] = {0u, 1u, 0x00u, 0x63u, 5u, 0u};
    n = node_frame_encode(frame, sizeof(frame), NODE_MSG_BLE_ADV_START, 0u, 1u, 1u, raw, 5u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_adv_start(&f, &(node_ble_adv_start_t){0}));
    n = node_frame_encode(frame, sizeof(frame), NODE_MSG_BLE_ADV_START, 0u, 1u, 1u, raw, 4u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_adv_start(&f, &(node_ble_adv_start_t){0}));
    n = node_frame_encode(frame, sizeof(frame), NODE_MSG_BLE_ADV_START, 0u, 1u, 1u, raw, 6u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          node_decode_ble_adv_start(&f, &(node_ble_adv_start_t){0}));
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ble_adv_start(NULL, sizeof(frame), 0u, 1u, 1u, &in));
    /* ACK for a BLE type round-trips (busy status). */
    node_ack_t ack_in = {.acked_type = NODE_MSG_BLE_ADV_START, .status = NODE_ERR_BUSY};
    n = node_encode_ack(frame, sizeof(frame), NODE_PROTO_FLAG_REPLY, 1u, 5u, &ack_in);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ack_t ack_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ack(&f, &ack_out));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BLE_ADV_START, ack_out.acked_type);
    TEST_ASSERT_EQUAL_UINT8(NODE_ERR_BUSY, ack_out.status);
}

static void test_pmkid_start_stop_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    node_pmkid_start_t st = {.channel = 6u, .duration_s = 15u};
    size_t n = node_encode_pmkid_start(frame, sizeof frame, NODE_PROTO_FLAG_NONE, 1u, 9u, &st);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PMKID_START, f.type);
    node_pmkid_start_t st_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_pmkid_start(&f, &st_out));
    TEST_ASSERT_EQUAL_UINT8(6u, st_out.channel);
    TEST_ASSERT_EQUAL_UINT8(15u, st_out.duration_s);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_pmkid_start(&f, NULL));
    node_pmkid_start_t bad = st;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_start(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad.channel = 15u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_start(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = st;
    bad.duration_s = 4u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_start(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad.duration_s = 61u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_start(frame, sizeof frame, 0u, 1u, 1u, &bad));
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_start(NULL, sizeof frame, 0u, 1u, 1u, &st));
    uint8_t raw[2] = {0u, 10u};
    n = node_frame_encode(frame, sizeof frame, NODE_MSG_PMKID_START, 0u, 1u, 1u, raw, 1u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_pmkid_start(&f, &st_out));
    n = node_frame_encode(frame, sizeof frame, NODE_MSG_PMKID_START, 0u, 1u, 1u, raw, 2u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_pmkid_start(&f, &st_out));

    n = node_encode_pmkid_stop(frame, sizeof frame, 0u, 1u, 4u);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PMKID_STOP, f.type);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n - 1u, &f));
    TEST_ASSERT_EQUAL_STRING("pmkid_start", node_msg_type_str(NODE_MSG_PMKID_START));
    TEST_ASSERT_EQUAL_STRING("pmkid_result", node_msg_type_str(NODE_MSG_PMKID_RESULT));
    TEST_ASSERT_EQUAL_STRING("pmkid_stop", node_msg_type_str(NODE_MSG_PMKID_STOP));
    TEST_ASSERT_EQUAL_STRING("pmkid_done", node_msg_type_str(NODE_MSG_PMKID_DONE));
}

static void test_pmkid_result_chunks_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    uint8_t line[300];
    for (size_t i = 0u; i < sizeof line; i++) {
        line[i] = (uint8_t)('a' + (i % 26u));
    }
    static const uint8_t k_ssid[6] = {'L', 'a', 'b', 'N', 'e', 't'};
    uint8_t bssid[6];
    fill_mac(bssid, 0x00u, 0x55u);
    size_t max_data = NODE_PROTO_MAX_PAYLOAD - NODE_PROTO_PMKID_HDR_LEN - sizeof k_ssid;
    TEST_ASSERT_EQUAL_size_t(217u, max_data);
    node_pmkid_result_t r0;
    memset(&r0, 0, sizeof r0);
    r0.chunk_idx = 0u;
    r0.chunk_total = 2u;
    r0.total_len = (uint16_t)sizeof line;
    r0.kind = (uint8_t)NODE_PMKID_KIND_PMKID;
    r0.ssid_len = sizeof k_ssid;
    memcpy(r0.ssid, k_ssid, sizeof k_ssid);
    memcpy(r0.bssid, bssid, 6u);
    r0.data_len = (uint8_t)max_data;
    memcpy(r0.data, line, max_data);
    size_t n = node_encode_pmkid_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 7u, &r0);
    TEST_ASSERT_EQUAL_UINT32(250u, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PMKID_RESULT, f.type);
    node_pmkid_result_t out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_pmkid_result(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(0u, out.chunk_idx);
    TEST_ASSERT_EQUAL_UINT8(2u, out.chunk_total);
    TEST_ASSERT_EQUAL_UINT16(300u, out.total_len);
    TEST_ASSERT_EQUAL_UINT8(NODE_PMKID_KIND_PMKID, out.kind);
    TEST_ASSERT_EQUAL_UINT8(6u, out.ssid_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ssid, out.ssid, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(bssid, out.bssid, 6u);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)max_data, out.data_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(line, out.data, max_data);
    node_pmkid_result_t r1 = r0;
    r1.chunk_idx = 1u;
    r1.kind = (uint8_t)NODE_PMKID_KIND_HS;
    r1.data_len = (uint8_t)(sizeof line - max_data);
    memcpy(r1.data, line + max_data, r1.data_len);
    n = node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 8u, &r1);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_pmkid_result(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(1u, out.chunk_idx);
    TEST_ASSERT_EQUAL_UINT8(NODE_PMKID_KIND_HS, out.kind);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(line + max_data, out.data, r1.data_len);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n - 1u, &f));

    node_pmkid_result_t big;
    memset(&big, 0, sizeof big);
    big.chunk_idx = 0u;
    big.chunk_total = 10u;
    big.total_len = 1400u;
    big.kind = (uint8_t)NODE_PMKID_KIND_HS;
    big.ssid_len = 32u;
    memset(big.ssid, 'S', 32u);
    memcpy(big.bssid, bssid, 6u);
    big.data_len = (uint8_t)(NODE_PROTO_MAX_PAYLOAD - NODE_PROTO_PMKID_HDR_LEN - 32u);
    memset(big.data, 'x', big.data_len);
    n = node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 9u, &big);
    TEST_ASSERT_EQUAL_UINT32(250u, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_pmkid_result(&f, &out));
    TEST_ASSERT_EQUAL_UINT8(32u, out.ssid_len);
    TEST_ASSERT_EQUAL_UINT16(1400u, out.total_len);

    node_pmkid_result_t bad = r0;
    bad.chunk_total = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.chunk_total = NODE_PROTO_PMKID_MAX_CHUNKS + 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.chunk_total = 1u;
    bad.chunk_idx = 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.total_len = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.total_len = NODE_PROTO_PMKID_LINE_MAX + 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.kind = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.kind = 3u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.ssid_len = 33u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.data_len = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.data_len = NODE_PROTO_PMKID_CHUNK_DATA_MAX + 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.chunk_total = 2u;
    bad.chunk_idx = 1u;
    bad.total_len = 2u;
    bad.data_len = 2u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = r0;
    bad.ssid_len = 31u;
    bad.chunk_total = 2u;
    bad.chunk_idx = 0u;
    bad.total_len = 500u;
    bad.data_len = NODE_PROTO_PMKID_CHUNK_DATA_MAX;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_result(frame, sizeof frame, 0u, 1u, 1u, &bad));

    uint8_t raw[64];
    memset(raw, 0, sizeof raw);
    raw[1] = 1u;
    raw[3] = 20u;
    raw[4] = 1u;
    raw[5] = 33u;
    memset(&raw[6], 'A', 33u);
    n = node_frame_encode(frame, sizeof frame, NODE_MSG_PMKID_RESULT, 0u, 1u, 1u, raw, 44u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_pmkid_result(&f, &out));
    memset(raw, 0, sizeof raw);
    raw[1] = 1u;
    raw[3] = 1u;
    raw[4] = 1u;
    n = node_frame_encode(frame, sizeof frame, NODE_MSG_PMKID_RESULT, 0u, 1u, 1u, raw, 12u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_pmkid_result(&f, &out));
    memset(raw, 0, sizeof raw);
    raw[1] = 2u;
    raw[3] = 1u;
    raw[4] = 1u;
    raw[12] = 'z';
    n = node_frame_encode(frame, sizeof frame, NODE_MSG_PMKID_RESULT, 0u, 1u, 1u, raw, 13u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_pmkid_result(&f, &out));
}

static void test_pmkid_done_and_ack_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    node_pmkid_done_t done = {.rx_frames = 1000u,
                              .eapol_frames = 12u,
                              .pmkid_count = 3u,
                              .hs_count = 2u,
                              .tx_err = 1u,
                              .rx_err = 4u,
                              .stop_reason = (uint8_t)NODE_PMKID_DONE_STOPPED};
    size_t n = node_encode_pmkid_done(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 11u, &done);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PMKID_DONE, f.type);
    node_pmkid_done_t out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_pmkid_done(&f, &out));
    TEST_ASSERT_EQUAL_UINT32(1000u, out.rx_frames);
    TEST_ASSERT_EQUAL_UINT32(12u, out.eapol_frames);
    TEST_ASSERT_EQUAL_UINT8(3u, out.pmkid_count);
    TEST_ASSERT_EQUAL_UINT8(2u, out.hs_count);
    TEST_ASSERT_EQUAL_UINT32(1u, out.tx_err);
    TEST_ASSERT_EQUAL_UINT32(4u, out.rx_err);
    TEST_ASSERT_EQUAL_UINT8(NODE_PMKID_DONE_STOPPED, out.stop_reason);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n - 1u, &f));
    node_pmkid_done_t bad = done;
    bad.pmkid_count = NODE_PROTO_PMKID_MAX_FINDINGS + 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_done(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = done;
    bad.hs_count = NODE_PROTO_PMKID_MAX_FINDINGS + 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_done(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = done;
    bad.stop_reason = (uint8_t)(NODE_PMKID_DONE_ABORTED + 1u);
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_pmkid_done(frame, sizeof frame, 0u, 1u, 1u, &bad));
    uint8_t raw[20];
    memset(raw, 0, sizeof raw);
    raw[18] = 4u;
    n = node_frame_encode(frame, sizeof frame, NODE_MSG_PMKID_DONE, 0u, 1u, 1u, raw, 19u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_pmkid_done(&f, &out));
    n = node_frame_encode(frame, sizeof frame, NODE_MSG_PMKID_DONE, 0u, 1u, 1u, raw, 18u);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_pmkid_done(&f, &out));

    node_ack_t ack = {.acked_type = NODE_MSG_PMKID_START, .status = NODE_ERR_BUSY};
    n = node_encode_ack(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 12u, &ack);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ack_t ack_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ack(&f, &ack_out));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PMKID_START, ack_out.acked_type);
}

static void set_version_and_crc(uint8_t *frame, size_t n, uint8_t version)
{
    frame[4] = version;
    uint16_t crc = node_crc16_ccitt(frame, n - NODE_PROTO_CRC_LEN);
    frame[n - 2u] = (uint8_t)(crc >> 8);
    frame[n - 1u] = (uint8_t)(crc & 0xFFu);
}

static void test_protocol_version_compatibility(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    /* Old Wi-Fi type keeps the v1 wire version byte. */
    size_t n = node_encode_ping(frame, sizeof(frame), 0u, 1u, 1u);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V1, frame[4]);
    /* A v2 frame carrying an old Wi-Fi type is accepted. */
    set_version_and_crc(frame, n, NODE_PROTO_VERSION);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_VERSION, f.version);
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PING, f.type);
    /* A v1 frame carrying a BLE type is refused. */
    node_ble_scan_req_t req = {.duration_s = 2u};
    n = node_encode_ble_scan_req(frame, sizeof(frame), 0u, 1u, 3u, &req);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    set_version_and_crc(frame, n, NODE_PROTO_VERSION_V1);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n, &f));
    /* Versions 0 and 4 are refused for any type; version 3 is accepted. */
    n = node_encode_ping(frame, sizeof(frame), 0u, 1u, 1u);
    set_version_and_crc(frame, n, 0x00u);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n, &f));
    set_version_and_crc(frame, n, 0x04u);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n, &f));
    /* Unknown type 26 is NOT_SUPPORTED, with the CRC still checked first. */
    n = node_encode_ping(frame, sizeof(frame), 0u, 1u, 1u);
    frame[5] = (uint8_t)(NODE_MSG_IR_SEND_REQ + 1u);
    uint16_t crc = node_crc16_ccitt(frame, n - NODE_PROTO_CRC_LEN);
    frame[n - 2u] = (uint8_t)(crc >> 8);
    frame[n - 1u] = (uint8_t)(crc & 0xFFu);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_NOT_SUPPORTED, node_frame_decode(frame, n, &f));
    /* PMKID messages are version 2 and refused with a v1 version byte. */
    node_pmkid_start_t pst = {.channel = 1u, .duration_s = 5u};
    n = node_encode_pmkid_start(frame, sizeof(frame), 0u, 1u, 3u, &pst);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    set_version_and_crc(frame, n, NODE_PROTO_VERSION_V1);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n, &f));
    /* BLE_ADV_STOP is version 2, empty payload, truncation refused. */
    n = node_encode_ble_adv_stop(frame, sizeof(frame), 0u, 1u, 8u);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION_V2, frame[4]);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n - 1u, &f));
}

static void test_nfc_req_result_chunks_and_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    /* NFC_REQ 1..5 s, wire version 3. */
    node_nfc_req_t req = {.timeout_s = 3u};
    size_t n = node_encode_nfc_req(frame, sizeof frame, 0u, 1u, 7u, &req);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 1u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION, frame[4]);
    TEST_ASSERT_EQUAL_HEX8(NODE_MSG_NFC_REQ, frame[5]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_nfc_req_t req_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_nfc_req(&f, &req_out));
    TEST_ASSERT_EQUAL_UINT8(3u, req_out.timeout_s);
    req.timeout_s = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_req(frame, sizeof frame, 0u, 1u, 1u, &req));
    req.timeout_s = 6u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_req(frame, sizeof frame, 0u, 1u, 1u, &req));
    req.timeout_s = 5u;
    n = node_encode_nfc_req(frame, sizeof frame, 0u, 1u, 1u, &req);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_nfc_req(&f, &req_out));
    /* A v2 frame carrying NFC_REQ is refused. */
    set_version_and_crc(frame, n, NODE_PROTO_VERSION_V2);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n, &f));

    /* Record round-trip (7-byte UID, NTAG215 -> type code 2). */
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
    node_nfc_tag_t tag_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_nfc_record_decode(rec, rec_len, &tag_out));
    TEST_ASSERT_EQUAL_UINT8(1u, tag_out.found);
    TEST_ASSERT_EQUAL_UINT8(7u, tag_out.uid_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(uid, tag_out.uid, 7u);
    TEST_ASSERT_EQUAL_HEX16(0x0044u, tag_out.atqa);
    TEST_ASSERT_EQUAL_UINT8(0x00u, tag_out.sak);
    TEST_ASSERT_EQUAL_UINT8(NODE_NFC_TYPE_NTAG215, tag_out.type);
    TEST_ASSERT_EQUAL_STRING("NTAG215", node_nfc_type_str(tag_out.type));

    /* No-tag record is the 6-byte all-zero header. */
    node_nfc_tag_t none;
    memset(&none, 0, sizeof none);
    rec_len = node_nfc_record_encode(&none, rec);
    TEST_ASSERT_EQUAL_UINT32(6u, (uint32_t)rec_len);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_nfc_record_decode(rec, rec_len, &tag_out));
    TEST_ASSERT_EQUAL_UINT8(0u, tag_out.found);
    TEST_ASSERT_EQUAL_UINT8(0u, tag_out.uid_len);
    /* Bad records: found 0 with UID, uid_len 11, wrong length, type 10. */
    uint8_t bad[11];
    memset(bad, 0, sizeof bad);
    bad[1] = 1u;
    bad[2] = 0xAAu;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_nfc_record_decode(bad, 7u, &tag_out));
    memset(bad, 0, sizeof bad);
    bad[0] = 1u;
    bad[1] = 11u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_nfc_record_decode(bad, 11u, &tag_out));
    bad[1] = 4u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_nfc_record_decode(bad, 9u, &tag_out));
    node_nfc_tag_t bad_tag = tag;
    bad_tag.type = 10u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_nfc_record_encode(&bad_tag, rec));
    rec_len = node_nfc_record_encode(&tag, rec);

    /* NFC_RESULT round-trip in two chunks (split record) and decode. */
    node_nfc_result_t r0;
    memset(&r0, 0, sizeof r0);
    r0.chunk_idx = 0u;
    r0.chunk_total = 2u;
    r0.total_len = (uint16_t)rec_len;
    r0.data_len = 5u;
    memcpy(r0.data, rec, 5u);
    n = node_encode_nfc_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 9u, &r0);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_nfc_result_t r0_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_nfc_result(&f, &r0_out));
    TEST_ASSERT_EQUAL_UINT8(0u, r0_out.chunk_idx);
    TEST_ASSERT_EQUAL_UINT8(2u, r0_out.chunk_total);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)rec_len, r0_out.total_len);
    TEST_ASSERT_EQUAL_UINT8(5u, r0_out.data_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(rec, r0_out.data, 5u);

    node_nfc_result_t r1 = r0;
    r1.chunk_idx = 1u;
    r1.data_len = (uint8_t)(rec_len - 5u);
    memcpy(r1.data, rec + 5u, r1.data_len);
    n = node_encode_nfc_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 9u, &r1);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_nfc_result(&f, &r0_out));
    TEST_ASSERT_EQUAL_UINT8(1u, r0_out.chunk_idx);
    TEST_ASSERT_EQUAL_UINT8(8u, r0_out.data_len);

    /* Strict bounds: chunk_total 0/5, idx >= total, total_len 5/17,
     * data_len 0 or past total_len, chunk_total > total_len. */
    node_nfc_result_t badr = r0;
    badr.chunk_total = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_result(frame, sizeof frame, 0u, 1u, 1u, &badr));
    badr = r0;
    badr.chunk_total = 5u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_result(frame, sizeof frame, 0u, 1u, 1u, &badr));
    badr = r0;
    badr.chunk_idx = 2u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_result(frame, sizeof frame, 0u, 1u, 1u, &badr));
    badr = r0;
    badr.total_len = 5u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_result(frame, sizeof frame, 0u, 1u, 1u, &badr));
    badr = r0;
    badr.total_len = 17u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_result(frame, sizeof frame, 0u, 1u, 1u, &badr));
    badr = r0;
    badr.data_len = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_result(frame, sizeof frame, 0u, 1u, 1u, &badr));
    badr = r0;
    badr.data_len = 10u; /* 0 + 10 > total_len 6 */
    badr.total_len = 6u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_nfc_result(frame, sizeof frame, 0u, 1u, 1u, &badr));
    /* Truncated / mutated frames are refused. */
    n = node_encode_nfc_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 1u, &r0);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n - 1u, &f));
    n = node_encode_nfc_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 1u, &r0);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    f.payload[4] = 4u; /* data_len no longer matches payload length */
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_nfc_result(&f, &r0_out));
}

static void test_ir_capture_and_send_bounds(void)
{
    uint8_t frame[NODE_PROTO_MAX_FRAME];
    node_frame_t f;
    /* IR_CAPTURE_REQ 2..10 s. */
    node_ir_capture_req_t creq = {.duration_s = 2u};
    size_t n = node_encode_ir_capture_req(frame, sizeof frame, 0u, 1u, 4u, &creq);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 1u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION, frame[4]);
    TEST_ASSERT_EQUAL_HEX8(NODE_MSG_IR_CAPTURE_REQ, frame[5]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ir_capture_req_t creq_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ir_capture_req(&f, &creq_out));
    TEST_ASSERT_EQUAL_UINT8(2u, creq_out.duration_s);
    creq.duration_s = 1u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ir_capture_req(frame, sizeof frame, 0u, 1u, 1u, &creq));
    creq.duration_s = 11u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ir_capture_req(frame, sizeof frame, 0u, 1u, 1u, &creq));
    creq.duration_s = 10u;
    n = node_encode_ir_capture_req(frame, sizeof frame, 0u, 1u, 1u, &creq);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ir_capture_req(&f, &creq_out));
    set_version_and_crc(frame, n, NODE_PROTO_VERSION_V2);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n, &f));

    /* IR_CAPTURE_RESULT round-trip: NEC addr 0x10 cmd 0x12, repeat flag,
     * raw_count 68, line "NEC addr=0x0010 cmd=0x012". */
    node_ir_capture_result_t res;
    memset(&res, 0, sizeof res);
    res.protocol = NODE_PROTO_IR_PROTO_NEC;
    res.flags = NODE_PROTO_IR_FLAG_REPEAT;
    res.addr_bits = 8u;
    res.cmd_bits = 8u;
    res.address = 0x10u;
    res.command = 0x12u;
    res.raw_count = 68u;
    static const char line[] = "NEC addr=0x0010 cmd=0x012";
    res.line_len = (uint8_t)(sizeof line - 1u);
    memcpy(res.line, line, res.line_len);
    n = node_encode_ir_capture_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 5u, &res);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ir_capture_result_t res_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ir_capture_result(&f, &res_out));
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_IR_PROTO_NEC, res_out.protocol);
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_IR_FLAG_REPEAT, res_out.flags);
    TEST_ASSERT_EQUAL_UINT8(8u, res_out.addr_bits);
    TEST_ASSERT_EQUAL_UINT8(8u, res_out.cmd_bits);
    TEST_ASSERT_EQUAL_UINT16(0x10u, res_out.address);
    TEST_ASSERT_EQUAL_UINT16(0x12u, res_out.command);
    TEST_ASSERT_EQUAL_UINT16(68u, res_out.raw_count);
    TEST_ASSERT_EQUAL_UINT8(res.line_len, res_out.line_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(line, res_out.line, res.line_len);

    /* Raw/no-signal result: protocol 0, raw_count 0, empty line. */
    node_ir_capture_result_t raw;
    memset(&raw, 0, sizeof raw);
    n = node_encode_ir_capture_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 5u, &raw);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + NODE_PROTO_IR_HDR_LEN + NODE_PROTO_CRC_LEN,
                             (uint32_t)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ir_capture_result(&f, &res_out));
    TEST_ASSERT_EQUAL_UINT8(0u, res_out.protocol);
    TEST_ASSERT_EQUAL_UINT16(0u, res_out.raw_count);

    /* Bounds: bad protocol, bad flags, field wider than bits, raw_count 257,
     * line_len 65, non-printable line, wrong payload length. */
    node_ir_capture_result_t bad = res;
    bad.protocol = 8u;
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_encode_ir_capture_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = res;
    bad.flags = 0x04u;
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_encode_ir_capture_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = res;
    bad.address = 0x100u; /* 9 bits > addr_bits 8 */
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_encode_ir_capture_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = res;
    bad.command = 0x100u;
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_encode_ir_capture_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = res;
    bad.raw_count = (uint16_t)(NODE_PROTO_IR_RAW_COUNT_MAX + 1u);
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_encode_ir_capture_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = res;
    bad.line_len = (uint8_t)(NODE_PROTO_IR_LINE_MAX + 1u);
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_encode_ir_capture_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    bad = res;
    bad.line[0] = 0x07u;
    TEST_ASSERT_EQUAL_UINT32(0u,
                             node_encode_ir_capture_result(frame, sizeof frame, 0u, 1u, 1u, &bad));
    n = node_encode_ir_capture_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 1u, &res);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_frame_decode(frame, n - 1u, &f));
    n = node_encode_ir_capture_result(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 1u, &res);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    f.payload[10] = (uint8_t)(f.payload[10] + 1u); /* line_len past payload */
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, node_decode_ir_capture_result(&f, &res_out));

    /* IR_SEND_REQ round-trip + protocol width checks + repeats 1..3. */
    node_ir_send_req_t sreq = {.protocol = NODE_PROTO_IR_PROTO_NEC,
                               .flags = 0u,
                               .address = 0x10u,
                               .command = 0x12u,
                               .repeats = 2u};
    n = node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 6u, &sreq);
    TEST_ASSERT_EQUAL_UINT32(NODE_PROTO_HDR_LEN + 7u + NODE_PROTO_CRC_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_HEX8(NODE_PROTO_VERSION, frame[4]);
    TEST_ASSERT_EQUAL_HEX8(NODE_MSG_IR_SEND_REQ, frame[5]);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ir_send_req_t sreq_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ir_send_req(&f, &sreq_out));
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_IR_PROTO_NEC, sreq_out.protocol);
    TEST_ASSERT_EQUAL_UINT8(0u, sreq_out.flags);
    TEST_ASSERT_EQUAL_UINT16(0x10u, sreq_out.address);
    TEST_ASSERT_EQUAL_UINT16(0x12u, sreq_out.command);
    TEST_ASSERT_EQUAL_UINT8(2u, sreq_out.repeats);
    /* SIRC20 has a 13-bit address; RC5 5-bit address / 7-bit command. */
    sreq.protocol = NODE_PROTO_IR_PROTO_SIRC20;
    sreq.address = 0x1FFFu;
    sreq.command = 0x7Fu;
    TEST_ASSERT_GREATER_THAN(0, (int)node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u,
                                                             &sreq));
    sreq.address = 0x2000u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u, &sreq));
    sreq.protocol = NODE_PROTO_IR_PROTO_RC5;
    sreq.address = 0x1Fu;
    sreq.command = 0x7Fu;
    TEST_ASSERT_GREATER_THAN(0, (int)node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u,
                                                             &sreq));
    sreq.address = 0x20u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u, &sreq));
    sreq.protocol = NODE_PROTO_IR_PROTO_NEC;
    sreq.address = 0x10u;
    sreq.command = 0x12u;
    sreq.repeats = 0u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u, &sreq));
    sreq.repeats = 4u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u, &sreq));
    sreq.repeats = 3u;
    sreq.protocol = NODE_PROTO_IR_PROTO_RAW;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u, &sreq));
    sreq.protocol = NODE_PROTO_IR_PROTO_NEC;
    sreq.flags = 0x02u;
    TEST_ASSERT_EQUAL_UINT32(0u, node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u, &sreq));
    sreq.flags = NODE_PROTO_IR_SEND_FLAG_TOGGLE;
    n = node_encode_ir_send_req(frame, sizeof frame, 0u, 1u, 1u, &sreq);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ir_send_req(&f, &sreq_out));
    TEST_ASSERT_EQUAL_UINT8(NODE_PROTO_IR_SEND_FLAG_TOGGLE, sreq_out.flags);
    /* ACK can acknowledge the new command type. */
    node_ack_t ack = {.acked_type = NODE_MSG_IR_SEND_REQ, .status = NODE_ERR_BUSY};
    n = node_encode_ack(frame, sizeof frame, NODE_PROTO_FLAG_REPLY, 1u, 2u, &ack);
    TEST_ASSERT_GREATER_THAN(0, (int)n);
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_frame_decode(frame, n, &f));
    node_ack_t ack_out;
    TEST_ASSERT_EQUAL_INT(AKN_OK, node_decode_ack(&f, &ack_out));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_IR_SEND_REQ, ack_out.acked_type);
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
    RUN_TEST(test_ble_scan_req_roundtrip_and_bounds);
    RUN_TEST(test_ble_scan_result_roundtrip_chunks_and_bounds);
    RUN_TEST(test_ble_adv_start_roundtrip_and_bounds);
    RUN_TEST(test_pmkid_start_stop_bounds);
    RUN_TEST(test_pmkid_result_chunks_and_bounds);
    RUN_TEST(test_pmkid_done_and_ack_bounds);
    RUN_TEST(test_protocol_version_compatibility);
    RUN_TEST(test_nfc_req_result_chunks_and_bounds);
    RUN_TEST(test_ir_capture_and_send_bounds);
    return UNITY_END();
}
