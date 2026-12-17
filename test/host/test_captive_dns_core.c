/*
 * test_captive_dns_core.c — pure captive DNS query parser and redirect
 * response builder (captive_dns_core.h, TASKS.md AKN-0008, ADR-0059) against
 * byte vectors. Pure core, host-only.
 */
#include <string.h>

#include "captive_dns_core.h"
#include "unity.h"

static const uint8_t k_query_example[] = {
    0x12, 0x34, 0x01, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
    0x07, 'e',  'x',  'a',  'm',  'p',  'l',  'e',  0x03, 'c',  'o',  'm',  0x00,
    0x00, 0x01, 0x00, 0x01,
};

static const uint8_t k_response_example[] = {
    0x12, 0x34, 0x81, 0x80, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00,
    0x07, 'e',  'x',  'a',  'm',  'p',  'l',  'e',  0x03, 'c',  'o',  'm',  0x00,
    0x00, 0x01, 0x00, 0x01,
    0xC0, 0x0C, 0x00, 0x01, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x04,
    0xC0, 0xA8, 0x04, 0x01,
};

static void test_parse_and_respond_a(void)
{
    captive_dns_query_t q;
    TEST_ASSERT_EQUAL(AKN_OK, captive_dns_parse_query(k_query_example, sizeof k_query_example,
                                                      &q));
    TEST_ASSERT_EQUAL_UINT16(0x1234u, q.id);
    TEST_ASSERT_EQUAL_UINT16(0x0100u, q.flags);
    TEST_ASSERT_EQUAL_UINT16(1u, q.qtype);
    TEST_ASSERT_EQUAL_UINT16(1u, q.qclass);
    TEST_ASSERT_EQUAL_STRING("example.com", (const char *)q.qname);
    TEST_ASSERT_EQUAL_UINT16(sizeof k_query_example, q.question_end);

    const uint8_t ip[4] = {192u, 168u, 4u, 1u};
    uint8_t out[CAPTIVE_DNS_MAX_RESPONSE];
    TEST_ASSERT_EQUAL_UINT32(sizeof k_response_example,
                             (uint32_t)captive_dns_build_response(&q, k_query_example,
                                                                  sizeof k_query_example, ip, out,
                                                                  sizeof out));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_response_example, out, sizeof k_response_example);

    /* Convenience wrapper gives the same bytes. */
    uint8_t out2[CAPTIVE_DNS_MAX_RESPONSE];
    size_t n = captive_dns_respond(k_query_example, sizeof k_query_example, ip, out2, sizeof out2);
    TEST_ASSERT_EQUAL_UINT32(sizeof k_response_example, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_response_example, out2, sizeof k_response_example);
}

static void test_rd_flag_and_root_name(void)
{
    uint8_t req[] = {
        0xAB, 0xCD, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x01, 0x00, 0x01,
    };
    captive_dns_query_t q;
    TEST_ASSERT_EQUAL(AKN_OK, captive_dns_parse_query(req, sizeof req, &q));
    TEST_ASSERT_EQUAL_STRING("", (const char *)q.qname);
    TEST_ASSERT_EQUAL_UINT16(0x0000u, q.flags);

    const uint8_t ip[4] = {10u, 0u, 0u, 1u};
    uint8_t out[CAPTIVE_DNS_MAX_RESPONSE];
    size_t n = captive_dns_respond(req, sizeof req, ip, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(12u + 5u + 16u, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8(0xABu, out[0]);
    TEST_ASSERT_EQUAL_UINT8(0xCDu, out[1]);
    TEST_ASSERT_EQUAL_UINT8(0x80u, out[2]); /* QR=1, RD=0, RA=1 */
    TEST_ASSERT_EQUAL_UINT8(0x80u, out[3]);
    TEST_ASSERT_EQUAL_UINT16(1u, (uint16_t)((out[6] << 8) | out[7]));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ip, &out[n - 4u], 4u);
}

static void test_non_a_is_noerror_empty(void)
{
    uint8_t req[sizeof k_query_example];
    memcpy(req, k_query_example, sizeof req);
    req[sizeof req - 4u] = 0x00u;
    req[sizeof req - 3u] = CAPTIVE_DNS_TYPE_AAAA; /* type 28 */
    req[sizeof req - 2u] = 0x00u;
    req[sizeof req - 1u] = 0x01u;
    const uint8_t ip[4] = {192u, 168u, 4u, 1u};
    uint8_t out[CAPTIVE_DNS_MAX_RESPONSE];
    size_t n = captive_dns_respond(req, sizeof req, ip, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(sizeof k_query_example, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8(0x81u, out[2]);
    TEST_ASSERT_EQUAL_UINT8(0x80u, out[3]);
    TEST_ASSERT_EQUAL_UINT16(0u, (uint16_t)((out[6] << 8) | out[7]));
    TEST_ASSERT_EQUAL_UINT16(0u, (uint16_t)((out[8] << 8) | out[9]));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(req + 12u, out + 12u, sizeof k_query_example - 12u);
}

static void test_trailing_bytes_and_response_cap(void)
{
    uint8_t req[sizeof k_query_example + 11u];
    memcpy(req, k_query_example, sizeof k_query_example);
    memcpy(req + sizeof k_query_example, "\x00\x00\x29\x10\x00\x00\x00\x00\x00\x00\x00", 11u);
    captive_dns_query_t q;
    TEST_ASSERT_EQUAL(AKN_OK, captive_dns_parse_query(req, sizeof req, &q));
    TEST_ASSERT_EQUAL_UINT16(sizeof k_query_example, q.question_end);
    const uint8_t ip[4] = {192u, 168u, 4u, 1u};
    uint8_t out[CAPTIVE_DNS_MAX_RESPONSE];
    size_t n = captive_dns_respond(req, sizeof req, ip, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT32(sizeof k_response_example, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_response_example, out, sizeof k_response_example);

    /* Insufficient response buffer and bad arguments. */
    TEST_ASSERT_EQUAL_UINT32(0u, captive_dns_respond(k_query_example, sizeof k_query_example, ip,
                                                     out, sizeof k_response_example - 1u));
    TEST_ASSERT_EQUAL_UINT32(0u, captive_dns_respond(k_query_example, sizeof k_query_example,
                                                     NULL, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT32(0u, captive_dns_respond(NULL, 29u, ip, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT32(0u, captive_dns_respond(k_query_example, sizeof k_query_example, ip,
                                                     NULL, sizeof out));
    TEST_ASSERT_EQUAL_UINT32(0u, captive_dns_build_response(&q, k_query_example, 20u, ip, out,
                                                            sizeof out));
}

static void assert_parse_rejected(const uint8_t *pkt, size_t len)
{
    captive_dns_query_t q;
    memset(&q, 0x5A, sizeof q);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, captive_dns_parse_query(pkt, len, &q));
    TEST_ASSERT_EQUAL_UINT16(0u, q.id);
    TEST_ASSERT_EQUAL_UINT16(0u, q.question_end);
}

static void test_parse_rejects(void)
{
    const uint8_t ip[4] = {192u, 168u, 4u, 1u};
    uint8_t out[CAPTIVE_DNS_MAX_RESPONSE];
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, captive_dns_parse_query(k_query_example, 11u, NULL));
    TEST_ASSERT_EQUAL_UINT32(0u, captive_dns_respond(k_query_example, 11u, ip, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT32(0u, captive_dns_respond(k_query_example,
                                                     CAPTIVE_DNS_MAX_QUERY + 1u, ip, out,
                                                     sizeof out));

    uint8_t req[sizeof k_query_example];
    memcpy(req, k_query_example, sizeof req);
    req[2] = 0x81u; /* QR=1 */
    assert_parse_rejected(req, sizeof req);
    memcpy(req, k_query_example, sizeof req);
    req[2] = 0x09u; /* opcode 1 */
    assert_parse_rejected(req, sizeof req);
    memcpy(req, k_query_example, sizeof req);
    req[5] = 0x00u; /* qdcount 0 */
    assert_parse_rejected(req, sizeof req);
    memcpy(req, k_query_example, sizeof req);
    req[5] = 0x02u; /* qdcount 2 */
    assert_parse_rejected(req, sizeof req);
    memcpy(req, k_query_example, sizeof req);
    req[12] = 0xC0u; /* compression pointer at qname */
    req[13] = 0x0Cu;
    assert_parse_rejected(req, sizeof req);
    memcpy(req, k_query_example, sizeof req);
    req[12] = 0x40u; /* reserved label type bits */
    assert_parse_rejected(req, sizeof req);
    memcpy(req, k_query_example, sizeof req);
    req[12] = 0x07u; /* label runs past len */
    assert_parse_rejected(req, 16u);
    memcpy(req, k_query_example, sizeof req);
    assert_parse_rejected(req, sizeof req - 1u); /* missing QCLASS byte */
    assert_parse_rejected(req, sizeof req - 4u); /* missing QTYPE/QCLASS */
    memcpy(req, k_query_example, sizeof req);
    req[13] = 0x00u; /* NUL byte inside a label */
    assert_parse_rejected(req, sizeof req);

    /* Name longer than 255 bytes: five 63-byte labels overflow the dotted
     * bound (4 x 63 + 3 dots = 255 fits, the fifth does not). */
    uint8_t longq[400];
    memset(longq, 0, sizeof longq);
    longq[5] = 1u;
    size_t off = 12u;
    for (int i = 0; i < 5; i++) {
        longq[off++] = 63u;
        memset(&longq[off], 'a', 63u);
        off += 63u;
    }
    longq[off++] = 0u;
    longq[off++] = 0u;
    longq[off++] = 1u;
    longq[off++] = 0u;
    longq[off++] = 1u;
    assert_parse_rejected(longq, off);
}

void setUp(void) {}
void tearDown(void) {}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_parse_and_respond_a);
    RUN_TEST(test_rd_flag_and_root_name);
    RUN_TEST(test_non_a_is_noerror_empty);
    RUN_TEST(test_trailing_bytes_and_response_cap);
    RUN_TEST(test_parse_rejects);
    return UNITY_END();
}
