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

/* IE helper (AKN-0024): append [id][len][data], reject overflow/NULL. */
void test_ie_append_and_bounds(void)
{
    uint8_t out[16];
    static const uint8_t data[3] = {0xAAu, 0xBBu, 0xCCu};
    TEST_ASSERT_EQUAL_size_t(5u, dot11_ie_append(out, 0u, sizeof out, 0x30u, data, 3u));
    static const uint8_t want[5] = {0x30u, 0x03u, 0xAAu, 0xBBu, 0xCCu};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);
    /* Second append starts at the returned offset. */
    TEST_ASSERT_EQUAL_size_t(8u, dot11_ie_append(out, 5u, sizeof out, 0x03u, data, 1u));
    TEST_ASSERT_EQUAL_UINT8(0x03u, out[5]);
    TEST_ASSERT_EQUAL_UINT8(0x01u, out[6]);
    TEST_ASSERT_EQUAL_UINT8(0xAAu, out[7]);
    /* Zero length emits header only (no data dereference). */
    TEST_ASSERT_EQUAL_size_t(2u, dot11_ie_append(out, 0u, sizeof out, 0x00u, NULL, 0u));
    /* Bad arguments and overflow. */
    TEST_ASSERT_EQUAL_size_t(0u, dot11_ie_append(NULL, 0u, sizeof out, 0x00u, data, 1u));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_ie_append(out, 0u, sizeof out, 0x00u, NULL, 1u));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_ie_append(out, 0u, sizeof out, 0x00u, data, 15u));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_ie_append(out, SIZE_MAX, sizeof out, 0x00u, data, 1u));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_ie_append(out, 15u, sizeof out, 0x00u, data, 1u));
}

/* Hidden beacon is a beacon with a zero-length SSID element. */
void test_hidden_beacon_vector(void)
{
    uint8_t out[DOT11_BEACON_FRAME_MAX];
    size_t n = dot11_beacon_build_hidden(&k_bssid, 6u, 100u, DOT11_CAP_ESS, 0u, out, sizeof out);
    size_t expect = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 2u + 2u + DOT11_RATES_LEN + 3u;
    TEST_ASSERT_EQUAL_size_t(expect, n);
    TEST_ASSERT_EQUAL_UINT8(0x80u, out[DOT11_OFF_FC]);
    size_t p = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN;
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_SSID, out[p]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[p + 1u]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_RATES, out[p + 2u]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_DS, out[p + 8u]);
    TEST_ASSERT_EQUAL_UINT8(0x06u, out[p + 10u]);
    /* Argument checks. */
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build_hidden(NULL, 6u, 100u, DOT11_CAP_ESS, 0u, out,
                                                           sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build_hidden(&k_bssid, 0u, 100u, DOT11_CAP_ESS, 0u,
                                                           out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build_hidden(&k_bssid, 6u, 0u, DOT11_CAP_ESS, 0u,
                                                           out, sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build_hidden(&k_bssid, 6u, 100u, DOT11_CAP_ESS, 0u,
                                                           out, expect - 1u));
}

/* Full-length 32-octet and multi-byte UTF-8 SSID beacons use raw octets. */
void test_full32_and_utf8_beacon_vectors(void)
{
    uint8_t out[DOT11_BEACON_FRAME_MAX];
    uint8_t ssid32[DOT11_SSID_MAX];
    for (size_t i = 0; i < sizeof ssid32; i++) {
        ssid32[i] = (uint8_t)('a' + (i % 26u));
    }
    size_t n = dot11_beacon_build(&k_bssid, ssid32, DOT11_SSID_MAX, 11u, 100u, DOT11_CAP_ESS, 0u,
                                  out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(DOT11_BEACON_FRAME_MAX, n);
    size_t p = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN;
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_SSID, out[p]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_SSID_MAX, out[p + 1u]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ssid32, &out[p + 2u], DOT11_SSID_MAX);
    /* 33 octets is refused. */
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build(&k_bssid, ssid32, 33u, 11u, 100u,
                                                    DOT11_CAP_ESS, 0u, out, sizeof out));

    /* UTF-8 "AKN-TEST-Ü" (11 octets, C3 9C for Ü). */
    static const uint8_t utf8[] = {'A', 'K', 'N', '-', 'T', 'E', 'S', 'T', '-', 0xC3u, 0x9Cu};
    n = dot11_beacon_build(&k_bssid, utf8, sizeof utf8, 1u, 100u, DOT11_CAP_ESS, 0u, out,
                           sizeof out);
    TEST_ASSERT_EQUAL_size_t(DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 2u + sizeof utf8 + 2u +
                                 DOT11_RATES_LEN + 3u,
                             n);
    p = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN;
    TEST_ASSERT_EQUAL_UINT8((uint8_t)sizeof utf8, out[p + 1u]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(utf8, &out[p + 2u], sizeof utf8);

    /* Emoji takes four UTF-8 octets and stays raw bytes. */
    static const uint8_t emoji[] = {'A', 'K', 'N', '-', 0xF0u, 0x9Fu, 0x93u, 0xA1u};
    n = dot11_beacon_build(&k_bssid, emoji, sizeof emoji, 6u, 100u, DOT11_CAP_ESS, 0u, out,
                           sizeof out);
    TEST_ASSERT_EQUAL_size_t(DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 2u + sizeof emoji + 2u +
                                 DOT11_RATES_LEN + 3u,
                             n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(emoji, &out[DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 2u],
                                  sizeof emoji);
}

/* RSN-look beacon: exact IE bytes for WPA2-CCMP and WPA3-SAE appearances. */
void test_rsn_look_beacon_vectors(void)
{
    uint8_t out[DOT11_RSN_FRAME_MAX];
    const uint8_t ssid[] = "AKN-RSN";
    const size_t ssid_len = sizeof ssid - 1u;
    size_t n = dot11_beacon_build_rsn_look(&k_bssid, ssid, (uint8_t)ssid_len, 6u, 100u, 0u,
                                           DOT11_RSN_LOOK_WPA2_CCMP, out, sizeof out);
    size_t rsn_len = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + DOT11_IE_HDR_LEN +
                     ssid_len + DOT11_IE_HDR_LEN + DOT11_RATES_LEN + DOT11_IE_HDR_LEN +
                     DOT11_DS_LEN + DOT11_IE_HDR_LEN + DOT11_RSN_IE_LEN;
    TEST_ASSERT_EQUAL_size_t(rsn_len, n);
    TEST_ASSERT_EQUAL_UINT8(0x11u, out[34]); /* capability ESS|privacy (LE) */
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[35]);
    size_t p = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 2u + ssid_len + 2u +
               DOT11_RATES_LEN + 3u;
    static const uint8_t want_wpa2[DOT11_IE_HDR_LEN + DOT11_RSN_IE_LEN] = {
        0x30u, 0x14u, 0x01u, 0x00u, 0x00u, 0x0Fu, 0xACu, 0x04u, 0x01u, 0x00u, 0x00u,
        0x0Fu, 0xACu, 0x04u, 0x01u, 0x00u, 0x00u, 0x0Fu, 0xACu, 0x02u, 0x00u, 0x00u,
    };
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_wpa2, &out[p], sizeof want_wpa2);

    /* WPA3-SAE differs only in the AKM suite type byte (0x08). */
    n = dot11_beacon_build_rsn_look(&k_bssid, ssid, (uint8_t)ssid_len, 6u, 100u, 1234u,
                                    DOT11_RSN_LOOK_WPA3_SAE, out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(rsn_len, n);
    TEST_ASSERT_EQUAL_UINT8(0x08u, out[p + 2u + 17u]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[p + 2u + 19u]);

    /* Bounds/arguments. */
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build_rsn_look(&k_bssid, ssid, 3u, 6u, 100u, 0u,
                                                             (dot11_rsn_look_t)9, out, sizeof out));
    uint8_t tiny[75];
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build_rsn_look(&k_bssid, ssid, 7u, 6u, 100u, 0u,
                                                             DOT11_RSN_LOOK_WPA2_CCMP, tiny,
                                                             sizeof tiny));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_beacon_build_rsn_look(NULL, ssid, 7u, 6u, 100u, 0u,
                                                             DOT11_RSN_LOOK_WPA2_CCMP, out,
                                                             sizeof out));
}

/* Mixed probe: SSID list with a wildcard slot and the extended-rates IE set. */
void test_probe_mixed_vectors(void)
{
    dot11_ssid_t list[2];
    memset(list, 0, sizeof list);
    list[0].len = 1u;
    list[0].data[0] = 'A';
    list[1].len = 2u;
    list[1].data[0] = 'B';
    list[1].data[1] = 'C';
    uint8_t out[DOT11_PROBE_MIX_FRAME_MAX];

    size_t n = dot11_probe_build_mixed(&k_src, list, 2u, 0u, 6u, out, sizeof out);
    size_t want_len = DOT11_HDR_LEN + 2u + 1u + 2u + DOT11_RATES_LEN + 2u +
                      DOT11_EXT_RATES_LEN + 2u + DOT11_DS_LEN;
    TEST_ASSERT_EQUAL_size_t(want_len, n);
    static const uint8_t want0[42] = {
        0x40, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x00,
        0x00, 0x01, 'A',
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96,
        0x32, 0x04, 0x0C, 0x12, 0x18, 0x24,
        0x03, 0x01, 0x06,
    };
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want0, out, sizeof want0);

    /* Variant 1 -> "BC", variant 2 -> wildcard (empty SSID), variant 3 -> "A" again. */
    n = dot11_probe_build_mixed(&k_src, list, 2u, 1u, 11u, out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(want_len + 1u, n);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0x02u, out[DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY("BC", &out[DOT11_OFF_BODY + 2u], 2u);
    TEST_ASSERT_EQUAL_UINT8(0x0Bu, out[n - 1u]);

    n = dot11_probe_build_mixed(&k_src, list, 2u, 2u, 6u, out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(41u, n);
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_SSID, out[DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_RATES, out[DOT11_OFF_BODY + 2u]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_EXT_RATES, out[DOT11_OFF_BODY + 8u]);

    n = dot11_probe_build_mixed(&k_src, list, 2u, 3u, 6u, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT8(0x01u, out[DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_UINT8('A', out[DOT11_OFF_BODY + 2u]);

    /* Empty list is always the wildcard; bad args and overflow refused. */
    n = dot11_probe_build_mixed(&k_src, NULL, 0u, 0u, 6u, out, sizeof out);
    TEST_ASSERT_EQUAL_size_t(41u, n);
    TEST_ASSERT_EQUAL_UINT8(0x00u, out[DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build_mixed(&k_src, NULL, 1u, 0u, 6u, out,
                                                         sizeof out));
    list[0].len = 33u;
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build_mixed(&k_src, list, 2u, 0u, 6u, out,
                                                         sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build_mixed(&k_src, list, 2u, 0u, 0u, out,
                                                         sizeof out));
    TEST_ASSERT_EQUAL_size_t(0u, dot11_probe_build_mixed(&k_src, list, 2u, 0u, 6u, out, 40u));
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
    RUN_TEST(test_ie_append_and_bounds);
    RUN_TEST(test_hidden_beacon_vector);
    RUN_TEST(test_full32_and_utf8_beacon_vectors);
    RUN_TEST(test_rsn_look_beacon_vectors);
    RUN_TEST(test_probe_mixed_vectors);
    return UNITY_END();
}
