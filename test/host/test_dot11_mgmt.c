/*
 * test_dot11_mgmt.c — 802.11 management-frame builder (akn_wifi_attack.h)
 * against spec-derived vectors. Pure core, host-only; no ESP-IDF.
 *
 * Non-HT management header, 24 octets (IEEE 802.11 clause 9.2.4):
 *   FC[0..1] duration[2..3] addr1[4..9] addr2[10..15] addr3[16..21] seq[22..23]
 * followed by the body. FC octet 0: subtype in bits 4-7, type management (0)
 * in bits 2-3; FC octet 1: To DS / From DS / retry / protected flags = 0.
 */
#include <stddef.h>
#include <string.h>

#include "akn_wifi_attack.h"
#include "akn_err.h"
#include "unity.h"

static const dot11_mac_t k_dst = {{0x00, 0x11, 0x22, 0x33, 0x44, 0x55}};
static const dot11_mac_t k_src = {{0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF}};
static const dot11_mac_t k_bssid = {{0x10, 0x20, 0x30, 0x40, 0x50, 0x60}};

void setUp(void) {}
void tearDown(void) {}

static size_t build_deauth(uint8_t reason, uint8_t *out, size_t cap)
{
    return dot11_mgmt_build(DOT11_MGMT_DEAUTH, NULL, &k_src, NULL, reason, "", out, cap);
}

/* Header + reason code = 26 octets; NULL dst and bssid both mean broadcast. */
void test_deauth_broadcast_header(void)
{
    uint8_t out[DOT11_HDR_LEN + DOT11_BODY_CODE_LEN];
    size_t n = build_deauth(0x09u, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(DOT11_HDR_LEN + DOT11_BODY_CODE_LEN, (uint32_t)n);

    TEST_ASSERT_EQUAL_UINT8(0xC0u, out[DOT11_OFF_FC]);      /* deauth, mgmt */
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_FC + 1u]); /* flags 0 */
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_DURATION]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_DURATION + 1u]);

    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        TEST_ASSERT_EQUAL_UINT8(DOT11_BROADCAST, out[DOT11_OFF_ADDR1 + i]);
    }
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_src.a, &out[DOT11_OFF_ADDR2], DOT11_ADDR_LEN);
    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        TEST_ASSERT_EQUAL_UINT8(DOT11_BROADCAST, out[DOT11_OFF_ADDR3 + i]);
    }
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_SEQ]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_SEQ + 1u]);

    TEST_ASSERT_EQUAL_UINT8(0x09u, out[DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_BODY + 1u]);
}

/* Explicit dst and bssid land in address 1 and address 3. */
void test_deauth_addressed(void)
{
    uint8_t out[DOT11_HDR_LEN + DOT11_BODY_CODE_LEN];
    size_t n = dot11_mgmt_build(DOT11_MGMT_DEAUTH, &k_dst, &k_src, &k_bssid, 0x07u, "", out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(DOT11_HDR_LEN + DOT11_BODY_CODE_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_dst.a, &out[DOT11_OFF_ADDR1], DOT11_ADDR_LEN);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_src.a, &out[DOT11_OFF_ADDR2], DOT11_ADDR_LEN);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_bssid.a, &out[DOT11_OFF_ADDR3], DOT11_ADDR_LEN);
    TEST_ASSERT_EQUAL_UINT8(0x07u, out[DOT11_OFF_BODY]);
}

void test_disassoc_reason_slot(void)
{
    uint8_t out[DOT11_HDR_LEN + DOT11_BODY_CODE_LEN];
    size_t n = dot11_mgmt_build(DOT11_MGMT_DISASSOC, &k_dst, &k_src, &k_bssid, 0x02u, "", out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(DOT11_HDR_LEN + DOT11_BODY_CODE_LEN, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8(0xA0u, out[DOT11_OFF_FC]); /* disassoc, mgmt */
    TEST_ASSERT_EQUAL_UINT8(0x02u, out[DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_BODY + 1u]);
}

/* Probe request: header + SSID IE + supported-rates IE + DS-parameter IE. */
void test_probe_request_elements(void)
{
    const char ssid[] = "Akn";
    uint8_t out[DOT11_FRAME_MAX];
    size_t n = dot11_mgmt_build(DOT11_MGMT_PROBE_REQ, &k_dst, &k_src, &k_bssid, 0, ssid, out, sizeof out);
    size_t expect = DOT11_HDR_LEN + 2u + strlen(ssid) + 2u + DOT11_RATES_LEN + 2u + DOT11_DS_LEN;
    TEST_ASSERT_EQUAL_UINT32((uint32_t)expect, (uint32_t)n);

    TEST_ASSERT_EQUAL_UINT8(0x40u, out[DOT11_OFF_FC]); /* probe req, mgmt */
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_dst.a, &out[DOT11_OFF_ADDR1], DOT11_ADDR_LEN);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_src.a, &out[DOT11_OFF_ADDR2], DOT11_ADDR_LEN);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_bssid.a, &out[DOT11_OFF_ADDR3], DOT11_ADDR_LEN);

    size_t p = DOT11_OFF_BODY;
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_SSID, out[p]);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)strlen(ssid), out[p + 1u]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ssid, &out[p + 2u], strlen(ssid));
    p += 2u + strlen(ssid);

    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_RATES, out[p]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_RATES_LEN, out[p + 1u]);
    p += 2u + DOT11_RATES_LEN;

    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_DS, out[p]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_DS_LEN, out[p + 1u]);
    TEST_ASSERT_EQUAL_UINT8(0x06u, out[p + 2u]);
}

void test_probe_request_wildcard_ssid(void)
{
    uint8_t out[DOT11_FRAME_MAX];
    size_t n = dot11_mgmt_build(DOT11_MGMT_PROBE_REQ, NULL, &k_src, NULL, 0, "", out, sizeof out);
    size_t expect = DOT11_HDR_LEN + 2u + 0u + 2u + DOT11_RATES_LEN + 2u + DOT11_DS_LEN;
    TEST_ASSERT_EQUAL_UINT32((uint32_t)expect, (uint32_t)n);
    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        TEST_ASSERT_EQUAL_UINT8(DOT11_BROADCAST, out[DOT11_OFF_ADDR1 + i]);
    }
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_SSID, out[DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_BODY + 1u]);
}

void test_probe_request_rejects_oversized_ssid(void)
{
    const char big[] = "0123456789012345678901234567890123"; /* 34 octets */
    uint8_t out[DOT11_FRAME_MAX];
    TEST_ASSERT_EQUAL_UINT32(0u,
        (uint32_t)dot11_mgmt_build(DOT11_MGMT_PROBE_REQ, NULL, &k_src, NULL, 0, big, out, sizeof out));
}

void test_bad_out_buffer_returns_zero(void)
{
    uint8_t tiny[3];
    size_t n = dot11_mgmt_build(DOT11_MGMT_DEAUTH, NULL, &k_src, NULL, 0x09u, "", tiny, sizeof tiny);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT32(0u,
        (uint32_t)dot11_mgmt_build(DOT11_MGMT_DEAUTH, &k_dst, &k_src, &k_bssid, 0x09u, "", NULL, 64u));
}

void test_unknown_kind_is_not_supported(void)
{
    uint8_t out[DOT11_HDR_LEN + DOT11_BODY_CODE_LEN];
    size_t n = dot11_mgmt_build((dot11_mgmt_kind_t)99u, NULL, &k_src, NULL, 0x09u, "", out, sizeof out);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, (akn_err_t)n);
}


/* Beacon frame: 24-byte header + 12-byte fixed parameters (LE timestamp,
 * LE beacon interval, LE capability) + SSID, supported-rates and DS IEs. */
void test_beacon_frame_vector(void)
{
    static const dot11_mac_t bssid = {{0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31}};
    static const uint8_t ssid[] = {'A', 'K', 'N'};
    uint8_t out[DOT11_BEACON_FRAME_MAX];
    size_t n = dot11_beacon_build(&bssid, ssid, 3u, 6u, 100u, DOT11_CAP_ESS,
                                  0x0102030405060708ULL, out, sizeof out);
    static const uint8_t want[DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 14u] = {
        0x80, 0x00, 0x00, 0x00,                         /* beacon, flags 0, duration 0 */
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,             /* addr1 broadcast */
        0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31,             /* addr2 BSSID */
        0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31,             /* addr3 BSSID */
        0x00, 0x00,                                     /* sequence 0 */
        0x08, 0x07, 0x06, 0x05, 0x04, 0x03, 0x02, 0x01, /* timestamp LE64 */
        0x64, 0x00,                                     /* beacon interval 100 LE16 */
        0x01, 0x00,                                     /* capability ESS LE16 */
        0x00, 0x03, 'A', 'K', 'N',                      /* SSID IE */
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96,             /* supported rates IE */
        0x03, 0x01, 0x06,                               /* DS params channel 6 */
    };
    TEST_ASSERT_EQUAL_size_t(sizeof want, n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);
}

void test_beacon_hidden_ssid_and_zero_timestamp(void)
{
    static const dot11_mac_t bssid = {{0x02, 0x00, 0x00, 0x00, 0x00, 0x01}};
    uint8_t out[DOT11_BEACON_FRAME_MAX];
    size_t n = dot11_beacon_build(&bssid, NULL, 0u, 14u, 200u, 0x0411u, 0u, out, sizeof out);
    size_t expect = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 2u + 2u + DOT11_RATES_LEN + 3u;
    TEST_ASSERT_EQUAL_size_t(expect, n);
    TEST_ASSERT_EQUAL_UINT8(0x80u, out[DOT11_OFF_FC]);
    for (size_t i = 0; i < 8u; i++) {
        TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_BODY + i]);
    }
    TEST_ASSERT_EQUAL_UINT8(0xC8u, out[32]); /* 200 LE16 */
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[33]);
    TEST_ASSERT_EQUAL_UINT8(0x11u, out[34]); /* capability 0x0411 LE16 */
    TEST_ASSERT_EQUAL_UINT8(0x04u, out[35]);
    size_t p = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN;
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_SSID, out[p]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[p + 1u]);
    p += 2u;
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_RATES, out[p]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_RATES_LEN, out[p + 1u]);
    p += 2u + DOT11_RATES_LEN;
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_DS, out[p]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_DS_LEN, out[p + 1u]);
    TEST_ASSERT_EQUAL_UINT8(14u, out[p + 2u]);
}

void test_beacon_invalid_args(void)
{
    static const dot11_mac_t bssid = {{0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31}};
    static const uint8_t ssid[] = {'A', 'K', 'N'};
    uint8_t out[DOT11_BEACON_FRAME_MAX];
    uint8_t tiny[10];
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(NULL, ssid, 3u, 6u, 100u, 1u, 0u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(&bssid, NULL, 3u, 6u, 100u, 1u, 0u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(&bssid, ssid, 33u, 6u, 100u, 1u, 0u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(&bssid, ssid, 3u, 0u, 100u, 1u, 0u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(&bssid, ssid, 3u, 15u, 100u, 1u, 0u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(&bssid, ssid, 3u, 6u, 0u, 1u, 0u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(&bssid, ssid, 3u, 6u, 100u, 1u, 0u, NULL, 128u));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(&bssid, ssid, 3u, 6u, 100u, 1u, 0u, tiny, sizeof tiny));
}

/* Explicit probe builder: own channel and raw SSID, same tail as the
 * legacy probe request. */
void test_probe_builder_vector(void)
{
    static const uint8_t ssid[] = {'A', 'B'};
    uint8_t out[DOT11_PROBE_FRAME_MAX];
    size_t n = dot11_probe_build(&k_src, ssid, 2u, 11u, out, sizeof out);
    static const uint8_t want[24 + 4 + 6 + 3] = {
        0x40, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x00,
        0x00, 0x02, 'A', 'B',
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96,
        0x03, 0x01, 0x0B,
    };
    TEST_ASSERT_EQUAL_size_t(sizeof want, n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);
}

void test_probe_builder_wildcard_and_invalid(void)
{
    uint8_t out[DOT11_PROBE_FRAME_MAX];
    size_t n = dot11_probe_build(&k_src, NULL, 0u, 1u, out, sizeof out);
    size_t expect = DOT11_HDR_LEN + 2u + 2u + DOT11_RATES_LEN + 3u;
    TEST_ASSERT_EQUAL_size_t(expect, n);
    TEST_ASSERT_EQUAL_UINT8(0x40u, out[DOT11_OFF_FC]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_SSID, out[DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_UINT8(0x01u, out[n - 1u]);
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build(NULL, NULL, 0u, 1u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build(&k_src, out, 33u, 1u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build(&k_src, NULL, 0u, 0u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build(&k_src, NULL, 0u, 15u, out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build(&k_src, NULL, 0u, 1u, NULL, 64u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_deauth_broadcast_header);
    RUN_TEST(test_deauth_addressed);
    RUN_TEST(test_disassoc_reason_slot);
    RUN_TEST(test_probe_request_elements);
    RUN_TEST(test_probe_request_wildcard_ssid);
    RUN_TEST(test_probe_request_rejects_oversized_ssid);
    RUN_TEST(test_bad_out_buffer_returns_zero);
    RUN_TEST(test_unknown_kind_is_not_supported);
    RUN_TEST(test_beacon_frame_vector);
    RUN_TEST(test_beacon_hidden_ssid_and_zero_timestamp);
    RUN_TEST(test_beacon_invalid_args);
    RUN_TEST(test_probe_builder_vector);
    RUN_TEST(test_probe_builder_wildcard_and_invalid);
    return UNITY_END();
}
