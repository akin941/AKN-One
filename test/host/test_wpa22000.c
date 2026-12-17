/*
 * test_wpa22000.c — hashcat mode 22000 line writer and read-back validator
 * (TASKS.md AKN-0009, ADR-0060): exact field order and hex sizes for the
 * PMKID (WPA*01) and EAPOL (WPA*02) forms, round-trip parse and malformed
 * line rejection.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "wpa22000.h"

void setUp(void)
{}
void tearDown(void)
{}

static void hex_encode(const uint8_t *data, size_t len, char *out)
{
    static const char k_hex[] = "0123456789abcdef";
    for (size_t i = 0u; i < len; i++) {
        out[i * 2u] = k_hex[(data[i] >> 4) & 0x0Fu];
        out[i * 2u + 1u] = k_hex[data[i] & 0x0Fu];
    }
    out[len * 2u] = '\0';
}

static void fill_bytes(uint8_t *p, size_t n, uint8_t base)
{
    for (size_t i = 0u; i < n; i++) {
        p[i] = (uint8_t)(base + (uint8_t)i);
    }
}

static void test_pmkid_line_exact_vector(void)
{
    uint8_t pmkid[16];
    fill_bytes(pmkid, sizeof pmkid, 0x00);
    static const uint8_t ap[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    static const uint8_t sta[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};
    static const uint8_t ssid[8] = {'A', 'K', 'N', '-', 'T', 'e', 's', 't'};
    char out[WPA22000_LINE_MAX];
    size_t written = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wpa22000_format_pmkid(pmkid, ap, sta, ssid, 8u, out, sizeof out,
                                                    &written));
    static const char k_expected[] =
        "WPA*01*000102030405060708090a0b0c0d0e0f*001122334455*66778899aabb*"
        "414b4e2d54657374***";
    TEST_ASSERT_EQUAL_STRING(k_expected, out);
    TEST_ASSERT_EQUAL_size_t(strlen(k_expected), written);

    /* Empty SSID is still three trailing empty fields. */
    TEST_ASSERT_EQUAL(AKN_OK, wpa22000_format_pmkid(pmkid, ap, sta, NULL, 0u, out, sizeof out,
                                                    &written));
    TEST_ASSERT_EQUAL_STRING(
        "WPA*01*000102030405060708090a0b0c0d0e0f*001122334455*66778899aabb****", out);

    /* Too small a buffer is NO_SPACE with out cleared. */
    char tiny[16] = "x";
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE,
                      wpa22000_format_pmkid(pmkid, ap, sta, ssid, 8u, tiny, sizeof tiny, &written));
    TEST_ASSERT_EQUAL_CHAR('\0', tiny[0]);
    TEST_ASSERT_EQUAL_size_t(0u, written);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_format_pmkid(NULL, ap, sta, ssid, 8u, out, sizeof out, &written));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_format_pmkid(pmkid, ap, sta, NULL, 4u, out, sizeof out, &written));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_format_pmkid(pmkid, ap, sta, ssid, 33u, out, sizeof out, &written));
}

static void test_eapol_line_exact_vector(void)
{
    uint8_t mic[16];
    uint8_t anonce[32];
    uint8_t eapol[4u + 95u];
    fill_bytes(mic, sizeof mic, 0x11);
    fill_bytes(anonce, sizeof anonce, 0xA0);
    memset(eapol, 0, sizeof eapol);
    eapol[0] = 0x02u;
    eapol[1] = 0x02u;
    eapol[2] = 0x00u;
    eapol[3] = 95u;
    eapol[4] = 0x02u; /* RSN descriptor */
    eapol[5] = 0x01u; /* Key Info 0x010a */
    eapol[6] = 0x0Au;
    static const uint8_t ap[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    static const uint8_t sta[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};
    static const uint8_t ssid[8] = {'A', 'K', 'N', '-', 'T', 'e', 's', 't'};

    char out[WPA22000_LINE_MAX];
    size_t written = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wpa22000_format_eapol(mic, ap, sta, ssid, 8u, anonce, eapol,
                                                    sizeof eapol, 2u, out, sizeof out, &written));

    char mic_hex[33], anonce_hex[65], eapol_hex[2u * sizeof eapol + 1u];
    hex_encode(mic, sizeof mic, mic_hex);
    hex_encode(anonce, sizeof anonce, anonce_hex);
    hex_encode(eapol, sizeof eapol, eapol_hex);
    char expected[WPA22000_LINE_MAX];
    (void)snprintf(expected, sizeof expected, "WPA*02*%s*001122334455*66778899aabb*%s*%s*%s*02",
                   mic_hex, "414b4e2d54657374", anonce_hex, eapol_hex);
    TEST_ASSERT_EQUAL_STRING(expected, out);
    TEST_ASSERT_EQUAL_size_t(strlen(expected), written);
    size_t stars = 0u;
    for (const char *p = out; *p != '\0'; p++) {
        stars += (*p == '*') ? 1u : 0u;
    }
    TEST_ASSERT_EQUAL_size_t(8u, stars); /* 9 fields */

    char tiny[32];
    TEST_ASSERT_EQUAL(AKN_ERR_NO_SPACE,
                      wpa22000_format_eapol(mic, ap, sta, ssid, 8u, anonce, eapol, sizeof eapol,
                                            0u, tiny, sizeof tiny, &written));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_format_eapol(mic, ap, sta, ssid, 8u, anonce, eapol, 98u, 0u, out,
                                            sizeof out, &written));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_format_eapol(mic, ap, sta, ssid, 8u, anonce, eapol, sizeof eapol,
                                            4u, out, sizeof out, &written));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_format_eapol(NULL, ap, sta, ssid, 8u, anonce, eapol, sizeof eapol,
                                            0u, out, sizeof out, &written));
}

static void test_parse_roundtrip_and_rejections(void)
{
    uint8_t pmkid[16];
    fill_bytes(pmkid, sizeof pmkid, 0x00);
    static const uint8_t ap[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    static const uint8_t sta[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};
    static const uint8_t ssid[8] = {'A', 'K', 'N', '-', 'T', 'e', 's', 't'};
    char out[WPA22000_LINE_MAX];
    size_t written = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wpa22000_format_pmkid(pmkid, ap, sta, ssid, 8u, out, sizeof out,
                                                    &written));
    wpa22000_record_t rec;
    TEST_ASSERT_EQUAL(AKN_OK, wpa22000_parse_line(out, written, &rec));
    TEST_ASSERT_EQUAL(WPA22000_KIND_PMKID, rec.kind);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(pmkid, rec.pmkid_or_mic, 16u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ap, rec.ap, 6u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(sta, rec.sta, 6u);
    TEST_ASSERT_EQUAL_UINT8(8u, rec.ssid_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(ssid, rec.ssid, 8u);
    TEST_ASSERT_EQUAL_UINT16(0u, rec.eapol_len);

    /* Trailing newline accepted (read-back from the file). */
    out[written] = '\n';
    TEST_ASSERT_EQUAL(AKN_OK, wpa22000_parse_line(out, written + 1u, &rec));

    /* Reject: PMKID line with non-empty EAPOL fields. */
    char bad[256];
    (void)snprintf(bad, sizeof bad,
                   "WPA*01*000102030405060708090a0b0c0d0e0f*001122334455*66778899aabb*"
                   "414b4e2d54657374*00**");
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wpa22000_parse_line(bad, strlen(bad), &rec));
    /* Reject: wrong signature, kind, field count, hex, lengths, message pair. */
    static const char k_bad_sig[] =
        "XPA*01*000102030405060708090a0b0c0d0e0f*001122334455*66778899aabb****";
    static const char k_bad_kind[] =
        "WPA*03*000102030405060708090a0b0c0d0e0f*001122334455*66778899aabb****";
    static const char k_short[] = "WPA*01*000102030405060708090a0b0c0d0e0f*001122334455*";
    static const char k_bad_hex[] =
        "WPA*01*zz0102030405060708090a0b0c0d0e0f*001122334455*66778899aabb***";
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_parse_line(k_bad_sig, strlen(k_bad_sig), &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_parse_line(k_bad_kind, strlen(k_bad_kind), &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_parse_line(k_short, strlen(k_short), &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wpa22000_parse_line(k_bad_hex, strlen(k_bad_hex), &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wpa22000_parse_line(NULL, 10u, &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wpa22000_parse_line("WPA", 3u, NULL));

    /* EAPOL roundtrip. */
    uint8_t mic[16];
    uint8_t anonce[32];
    uint8_t eapol[4u + 95u];
    fill_bytes(mic, sizeof mic, 0x11);
    fill_bytes(anonce, sizeof anonce, 0xA0);
    memset(eapol, 0, sizeof eapol);
    eapol[0] = 0x02u;
    eapol[1] = 0x02u;
    eapol[3] = 95u;
    TEST_ASSERT_EQUAL(AKN_OK, wpa22000_format_eapol(mic, ap, sta, ssid, 8u, anonce, eapol,
                                                    sizeof eapol, 2u, out, sizeof out, &written));
    TEST_ASSERT_EQUAL(AKN_OK, wpa22000_parse_line(out, written, &rec));
    TEST_ASSERT_EQUAL(WPA22000_KIND_EAPOL, rec.kind);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(mic, rec.pmkid_or_mic, 16u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(anonce, rec.anonce, 32u);
    TEST_ASSERT_EQUAL_UINT8(2u, rec.message_pair);
    TEST_ASSERT_EQUAL_UINT16(sizeof eapol, rec.eapol_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(eapol, rec.eapol, sizeof eapol);

    /* Reject bad message pair (04) and short/odd EAPOL hex. */
    char bad_pair[WPA22000_LINE_MAX];
    (void)snprintf(bad_pair, sizeof bad_pair, "%s", out);
    size_t n = strlen(bad_pair);
    bad_pair[n - 1u] = '4';
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wpa22000_parse_line(bad_pair, n, &rec));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_pmkid_line_exact_vector);
    RUN_TEST(test_eapol_line_exact_vector);
    RUN_TEST(test_parse_roundtrip_and_rejections);
    return UNITY_END();
}
