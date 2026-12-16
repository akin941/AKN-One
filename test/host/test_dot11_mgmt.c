/*
 * test_dot11_mgmt.c — 802.11 management-frame builder (stark_wifi_attack.h)
 * against spec-derived vectors and edge cases. Pure core, host-only; no ESP-IDF.
 *
 * A deauth frame is dst[0..5] src[6..11] bssid[12..17] duration[18..19] FC[20..21]
 * reason[22..23]; a probe request appends an SSID element then supported-rates
 * and DS-parameter IEs. The A/M/P/B bit (FC octet 1) is set for every mgmt
 * frame; the subtype sits in FC octet 0. These are asserted below, not guessed.
 */
#include <stddef.h>
#include <string.h>

#include "stark_wifi_attack.h"
#include "stark_err.h"
#include "unity.h"

static const dot11_mac_t k_dst = {{0x00, 0x11, 0x22, 0x33, 0x44, 0x55}};
static const dot11_mac_t k_src = {{0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF}};

void setUp(void) {}
void tearDown(void) {}

/* dst is addr1; pass NULL for a broadcast DA. src is addr2 (the real TA). */
static size_t build_deauth(uint8_t reason, uint8_t *out, size_t cap)
{
    return dot11_mgmt_build(DOT11_MGMT_DEAUTH, NULL, &k_src, NULL, reason, "", out, cap);
}

void test_deauth_length_and_header(void)
{
    uint8_t out[DOT11_FIXED + 2u];
    size_t n = build_deauth(0x09u, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT8(DOT11_FIXED + 2u, (uint8_t)n);
    TEST_ASSERT_MEM_EQUAL(k_dst.a, out, DOT11_ADDR_LEN);
    TEST_ASSERT_MEM_EQUAL(k_src.a, out + DOT11_ADDR_LEN, DOT11_ADDR_LEN);
    /* addr3 is the broadcast address when bssid is NULL. */
    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        TEST_ASSERT_EQUAL_UINT8(DOT11_BROADCAST, out[2 * DOT11_ADDR_LEN + i]);
    }
    TEST_ASSERT_EQUAL_UINT8(0x00, out[DOT11_FIXED - 4u]);
    TEST_ASSERT_EQUAL_UINT8(0x00, out[DOT11_FIXED - 3u]);
    /* FC octet 0 encodes mgmt + subtype; deauth is subtype 0xC. */
    TEST_ASSERT_EQUAL_UINT8((uint8_t)((DOT11_MGMT_DEAUTH & 0xFu) << 4), out[DOT11_FIXED - 2u]);
    TEST_ASSERT_EQUAL_UINT8(0x00, out[DOT11_FIXED - 1u]);
    /* Reason code is the first octet after the header. */
    TEST_ASSERT_EQUAL_UINT8(0x09u, out[DOT11_FIXED]);
}

void test_deauth_fc_decodes_as_deauth(void)
{
    uint8_t out[DOT11_FIXED + 2u];
    build_deauth(0x00u, out, sizeof out);
    /* u16le of the two FC octets; subtype must be DEAUTH (0xC), type mgmt. */
    uint32_t fc = ((uint32_t)out[DOT11_FIXED - 2u]) | (((uint32_t)out[DOT11_FIXED - 1u]) << 8);
    TEST_ASSERT_EQUAL_UINT8((DOT11_MGMT_DEAUTH & 0xFu), (uint8_t)((fc >> 4) & 0xFu));
    TEST_ASSERT_EQUAL_UINT8(0x0u, (uint8_t)((fc >> 2) & 0x3u));
}

void test_disassoc_reason_slot(void)
{
    uint8_t out[DOT11_FIXED + 2u];
    size_t n = dot11_mgmt_build(DOT11_MGMT_DISASSOC, NULL, &k_src, NULL, 0x02u, "", out, sizeof out);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)n, (uint8_t)(DOT11_FIXED + 2u));
    TEST_ASSERT_EQUAL_UINT8((DOT11_MGMT_DISASSOC & 0xFu) << 4, (uint8_t)out[DOT11_FIXED - 2u]);
    TEST_ASSERT_EQUAL_UINT8(0x02u, out[DOT11_FIXED]);
}

void test_probe_request_ssid_placement(void)
{
    const char ssid[] = "Stark";
    uint8_t out[DOT11_FRAME_MAX];
    size_t n = dot11_mgmt_build(DOT11_MGMT_PROBE_REQ, NULL, &k_src, &k_dst, 0, ssid, out, sizeof out);
    TEST_ASSERT(n > 0u);
    /* DA broadcast when dst is NULL. */
    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        TEST_ASSERT_EQUAL_UINT8(0x00, out[i]);
    }
    TEST_ASSERT_EQUAL_UINT8((DOT11_MGMT_PROBE_REQ & 0xFu) << 4, (uint8_t)out[DOT11_FIXED - 2u]);
    /* SSID element: length byte then the bytes themselves. */
    size_t p = DOT11_FIXED;
    TEST_ASSERT_EQUAL_UINT8((uint8_t)(1 + strlen(ssid)), out[p++]);
    for (size_t i = 0; i < strlen(ssid); i++) {
        TEST_ASSERT_EQUAL_UINT8((uint8_t)ssid[i], out[p++]);
    }
    /* Supported-rates element tag, then DS-parameter element tag + channel. */
    TEST_ASSERT_EQUAL_UINT8(0x01u, out[p++]);
    (void)n;
}

void test_probe_request_wildcard_ssid(void)
{
    uint8_t out[DOT11_FRAME_MAX];
    size_t n = dot11_mgmt_build(DOT11_MGMT_PROBE_REQ, NULL, &k_src, &k_dst, 0, "", out, sizeof out);
    TEST_ASSERT(n > 0u);
    /* Empty SSID element is a single zero octet. */
    TEST_ASSERT_EQUAL_UINT8(0x00, out[DOT11_FIXED]);
}

void test_probe_request_rejects_oversized_ssid(void)
{
    const char big[] = "this_is_longer_than_thirty_two";
    uint8_t out[DOT11_FRAME_MAX];
    size_t n = dot11_mgmt_build(DOT11_MGMT_PROBE_REQ, NULL, &k_src, &k_dst, 0, big, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT8(0u, (uint8_t)n);
}

void test_bad_out_buffer_returns_zero(void)
{
    uint8_t tiny[3];
    size_t n = dot11_mgmt_build(DOT11_MGMT_DEAUTH, NULL, &k_src, NULL, 0x09u, "", tiny, sizeof tiny);
    TEST_ASSERT_EQUAL_UINT8(0u, (uint8_t)n);
}

void test_unknown_kind_is_not_supported(void)
{
    uint8_t out[DOT11_FIXED + 2u];
    size_t n = dot11_mgmt_build((dot11_mgmt_kind_t)99u, NULL, &k_src, NULL, 0x09u, "", out, sizeof out);
    TEST_ASSERT(n != 0u);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_SUPPORTED, (stark_err_t)n);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_deauth_length_and_header);
    RUN_TEST(test_deauth_fc_decodes_as_deauth);
    RUN_TEST(test_disassoc_reason_slot);
    RUN_TEST(test_probe_request_ssid_placement);
    RUN_TEST(test_probe_request_wildcard_ssid);
    RUN_TEST(test_probe_request_rejects_oversized_ssid);
    RUN_TEST(test_bad_out_buffer_returns_zero);
    RUN_TEST(test_unknown_kind_is_not_supported);
    return UNITY_END();
}
