/*
 * test_pcap_writer.c — classic PCAP writer for captured 802.11 frames
 * (TASKS.md AKN-0004, ADR-0052): byte-level vectors for the global header and
 * packet records, truthful truncated/full lengths, ring export through a sink
 * and error propagation. Pure.
 */
#include <string.h>

#include "pcap_writer.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
    int calls;
    int fail_at_call;
} sink_t;

static akn_err_t sink_write(const uint8_t *data, size_t len, void *ctx)
{
    sink_t *s = ctx;
    s->calls++;
    if (s->fail_at_call > 0 && s->calls >= s->fail_at_call) {
        return AKN_ERR_IO;
    }
    if (len > s->cap - s->len) {
        return AKN_ERR_NO_SPACE;
    }
    memcpy(s->buf + s->len, data, len);
    s->len += len;
    return AKN_OK;
}

static const uint8_t k_global_hdr[PCAP_GLOBAL_HEADER_LEN] = {
    0xD4, 0xC3, 0xB2, 0xA1, /* magic 0xa1b2c3d4 little-endian */
    0x02, 0x00,             /* major 2 */
    0x04, 0x00,             /* minor 4 */
    0x00, 0x00, 0x00, 0x00, /* thiszone */
    0x00, 0x00, 0x00, 0x00, /* sigfigs */
    0x2A, 0x09, 0x00, 0x00, /* snaplen 2346 */
    0x69, 0x00, 0x00, 0x00, /* network LINKTYPE_IEEE802_11 (105) */
};

static void test_global_header_vector(void)
{
    uint8_t out[PCAP_GLOBAL_HEADER_LEN];
    memset(out, 0, sizeof out);
    TEST_ASSERT_EQUAL(AKN_OK, pcap_encode_global_header(out, sizeof out));
    TEST_ASSERT_EQUAL_MEMORY(k_global_hdr, out, sizeof k_global_hdr);

    uint8_t tiny[PCAP_GLOBAL_HEADER_LEN - 1u];
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_encode_global_header(tiny, sizeof tiny));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_encode_global_header(NULL, 24u));

    sink_t s = {.buf = out, .cap = sizeof out, .len = 0, .calls = 0, .fail_at_call = 0};
    memset(out, 0, sizeof out);
    TEST_ASSERT_EQUAL(AKN_OK, pcap_write_global_header(sink_write, &s));
    TEST_ASSERT_EQUAL_size_t(PCAP_GLOBAL_HEADER_LEN, s.len);
    TEST_ASSERT_EQUAL_MEMORY(k_global_hdr, out, sizeof k_global_hdr);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_write_global_header(NULL, &s));
}

static void test_packet_record_vectors(void)
{
    wifi_capture_frame_t f;
    memset(&f, 0, sizeof f);
    f.timestamp_us = 1000007ULL; /* ts_sec 1, ts_usec 7 */
    f.len = 4u;
    f.wire_len = 4u;
    f.data[0] = 0xDE;
    f.data[1] = 0xAD;
    f.data[2] = 0xBE;
    f.data[3] = 0xEF;

    static const uint8_t hdr[PCAP_PACKET_HEADER_LEN] = {
        0x01, 0x00, 0x00, 0x00, /* ts_sec 1 */
        0x07, 0x00, 0x00, 0x00, /* ts_usec 7 */
        0x04, 0x00, 0x00, 0x00, /* incl_len 4 */
        0x04, 0x00, 0x00, 0x00, /* orig_len 4 */
    };
    static const uint8_t rec[PCAP_PACKET_HEADER_LEN + 4u] = {
        0x01, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x04, 0x00,
        0x00, 0x00, 0x04, 0x00, 0x00, 0x00, 0xDE, 0xAD, 0xBE, 0xEF,
    };

    uint8_t out[PCAP_PACKET_HEADER_LEN + 4u];
    size_t written = 0;
    TEST_ASSERT_EQUAL(AKN_OK, pcap_encode_packet_header(&f, out, sizeof out));
    TEST_ASSERT_EQUAL_MEMORY(hdr, out, sizeof hdr);

    TEST_ASSERT_EQUAL(AKN_OK, pcap_encode_packet(&f, out, sizeof out, &written));
    TEST_ASSERT_EQUAL_size_t(sizeof rec, written);
    TEST_ASSERT_EQUAL_MEMORY(rec, out, sizeof rec);

    /* Too-small output or malformed metadata is refused. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_encode_packet(&f, out, sizeof rec - 1u, &written));
    TEST_ASSERT_EQUAL_size_t(0u, written);
    wifi_capture_frame_t bad = f;
    bad.wire_len = 3u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_encode_packet_header(&bad, out, sizeof out));
    bad = f;
    bad.len = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_encode_packet_header(&bad, out, sizeof out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_encode_packet_header(NULL, out, sizeof out));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_encode_packet_header(&f, out, 15u));

    sink_t s = {.buf = out, .cap = sizeof out, .len = 0, .calls = 0, .fail_at_call = 0};
    TEST_ASSERT_EQUAL(AKN_OK, pcap_write_packet(&f, sink_write, &s));
    TEST_ASSERT_EQUAL_size_t(sizeof rec, s.len);
    TEST_ASSERT_EQUAL_INT(2, s.calls); /* header, then raw octets */
    TEST_ASSERT_EQUAL_MEMORY(rec, out, sizeof rec);
}

static void test_truncated_lengths_are_truthful(void)
{
    wifi_capture_frame_t f;
    memset(&f, 0, sizeof f);
    f.timestamp_us = (uint64_t)0x11223344u * 1000000ULL + 5ULL; /* sec 0x11223344, usec 5 */
    f.len = 128u;
    f.wire_len = 300u;
    f.truncated = true;

    static const uint8_t hdr[PCAP_PACKET_HEADER_LEN] = {
        0x44, 0x33, 0x22, 0x11, /* ts_sec */
        0x05, 0x00, 0x00, 0x00, /* ts_usec */
        0x80, 0x00, 0x00, 0x00, /* incl_len 128 */
        0x2C, 0x01, 0x00, 0x00, /* orig_len 300 */
    };
    uint8_t out[PCAP_PACKET_HEADER_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, pcap_encode_packet_header(&f, out, sizeof out));
    TEST_ASSERT_EQUAL_MEMORY(hdr, out, sizeof hdr);

    /* Maximum-length frame header. */
    f.len = (uint16_t)WIFI_CAPTURE_FRAME_MAX;
    f.wire_len = (uint16_t)WIFI_CAPTURE_FRAME_MAX;
    f.truncated = false;
    out[8] = out[9] = out[10] = out[11] = 0;
    out[12] = out[13] = out[14] = out[15] = 0;
    TEST_ASSERT_EQUAL(AKN_OK, pcap_encode_packet_header(&f, out, sizeof out));
    static const uint8_t max_len[] = {0x2A, 0x09, 0x00, 0x00};
    TEST_ASSERT_EQUAL_MEMORY(max_len, out + 8, sizeof max_len);
    TEST_ASSERT_EQUAL_MEMORY(max_len, out + 12, sizeof max_len);
}

static void test_ring_export_vector(void)
{
    wifi_capture_ring_t ring;
    capture_ring_init(&ring);
    uint8_t d0[2] = {0xAA, 0xBB};
    uint8_t d1[3] = {0xCC, 0xDD, 0xEE};
    TEST_ASSERT_EQUAL(
        AKN_OK, capture_ring_push_raw(&ring, d0, sizeof d0, sizeof d0, -40, 1u, 1000007ULL, false));
    TEST_ASSERT_EQUAL(AKN_OK, capture_ring_push_raw(&ring, d1, sizeof d1, 10u, -55, 6u, 2000000ULL,
                                                    false)); /* wire_len > len -> truncated */

    uint8_t buf[256];
    memset(buf, 0, sizeof buf);
    sink_t s = {.buf = buf, .cap = sizeof buf, .len = 0, .calls = 0, .fail_at_call = 0};
    TEST_ASSERT_EQUAL(AKN_OK, pcap_write_ring(&ring, sink_write, &s));
    size_t want =
        PCAP_GLOBAL_HEADER_LEN + (PCAP_PACKET_HEADER_LEN + 2u) + (PCAP_PACKET_HEADER_LEN + 3u);
    TEST_ASSERT_EQUAL_size_t(want, s.len);
    TEST_ASSERT_EQUAL_MEMORY(k_global_hdr, buf, sizeof k_global_hdr);

    size_t off = PCAP_GLOBAL_HEADER_LEN;
    static const uint8_t p0[] = {
        0x01, 0x00, 0x00, 0x00, 0x07, 0x00, 0x00, 0x00, 0x02,
        0x00, 0x00, 0x00, 0x02, 0x00, 0x00, 0x00, 0xAA, 0xBB,
    };
    TEST_ASSERT_EQUAL_MEMORY(p0, buf + off, sizeof p0);
    off += sizeof p0;
    static const uint8_t p1[] = {
        0x02, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, /* ts_sec 2, usec 0 */
        0x03, 0x00, 0x00, 0x00,                         /* incl_len 3 */
        0x0A, 0x00, 0x00, 0x00,                         /* orig_len 10 */
        0xCC, 0xDD, 0xEE,
    };
    TEST_ASSERT_EQUAL_MEMORY(p1, buf + off, sizeof p1);

    /* Empty ring is still a valid header-only PCAP. */
    wifi_capture_ring_t empty;
    capture_ring_init(&empty);
    sink_t se = {.buf = buf, .cap = sizeof buf, .len = 0, .calls = 0, .fail_at_call = 0};
    TEST_ASSERT_EQUAL(AKN_OK, pcap_write_ring(&empty, sink_write, &se));
    TEST_ASSERT_EQUAL_size_t(PCAP_GLOBAL_HEADER_LEN, se.len);

    /* Sink errors stop the write and propagate. */
    sink_t sf = {.buf = buf, .cap = sizeof buf, .len = 0, .calls = 0, .fail_at_call = 2};
    TEST_ASSERT_EQUAL(AKN_ERR_IO, pcap_write_ring(&ring, sink_write, &sf));
    sink_t sg = {.buf = buf, .cap = sizeof buf, .len = 0, .calls = 0, .fail_at_call = 1};
    TEST_ASSERT_EQUAL(AKN_ERR_IO, pcap_write_ring(&ring, sink_write, &sg));

    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_write_ring(NULL, sink_write, &s));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_write_ring(&ring, NULL, &s));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_write_packet(NULL, sink_write, &s));
    wifi_capture_frame_t bad = {0};
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, pcap_write_packet(&bad, sink_write, &s));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_global_header_vector);
    RUN_TEST(test_packet_record_vectors);
    RUN_TEST(test_truncated_lengths_are_truthful);
    RUN_TEST(test_ring_export_vector);
    return UNITY_END();
}
