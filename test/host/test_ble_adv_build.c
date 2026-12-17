/*
 * test_ble_adv_build.c — BLE advertising payload builders from
 * akn_ble_attack (TASKS.md AKN-0010 AC 1, ADR-0053) against spec-derived byte
 * vectors: Flags, 16/128-bit Service UUID lists, Local Name, Manufacturer
 * Data, Service Data, iBeacon and Eddystone-URL/UID. Built payloads also
 * round-trip through the receive-side ble_adv parser (akn_ble) where it
 * understands the field. Pure core; no ESP-IDF.
 */
#include <stddef.h>
#include <string.h>

#include "akn_ble_attack.h"
#include "ble_adv.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static const uint8_t k_uuid[16] = {0xE2, 0xC5, 0x6D, 0xB5, 0xDF, 0xFB, 0x48, 0xD2,
                                   0xB0, 0x60, 0xD0, 0xF5, 0xA7, 0x10, 0x96, 0xE0};

static void test_flags(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    size_t n = ble_adv_ad_flags(out, 0, sizeof out, BLE_AD_FLAG_DEFAULT);
    TEST_ASSERT_EQUAL_UINT32(3u, (uint32_t)n);
    static const uint8_t want[] = {0x02, 0x01, 0x06};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);
}

static void test_uuid16_list(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    const uint16_t uuids[] = {0x180F, 0x180A};
    size_t n = ble_adv_ad_uuid16(out, 0, sizeof out, uuids, 2, true);
    static const uint8_t want[] = {0x05, 0x03, 0x0F, 0x18, 0x0A, 0x18};
    TEST_ASSERT_EQUAL_UINT32(sizeof want, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);

    n = ble_adv_ad_uuid16(out, 0, sizeof out, uuids, 1, false);
    static const uint8_t want_partial[] = {0x03, 0x02, 0x0F, 0x18};
    TEST_ASSERT_EQUAL_UINT32(sizeof want_partial, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_partial, out, sizeof want_partial);

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_uuid16(out, 0, sizeof out, NULL, 1, true));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_uuid16(out, 0, sizeof out, uuids, 0, true));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_uuid16(out, 0, sizeof out, uuids, 15, true));
}

static void test_uuid128_list(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    size_t n = ble_adv_ad_uuid128(out, 0, sizeof out, k_uuid, 1, false);
    TEST_ASSERT_EQUAL_UINT32(18u, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8(0x11u, out[0]);
    TEST_ASSERT_EQUAL_UINT8(0x06u, out[1]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_uuid, out + 2, 16u);

    n = ble_adv_ad_uuid128(out, 0, sizeof out, k_uuid, 1, true);
    TEST_ASSERT_EQUAL_UINT8(0x07u, out[1]);
    TEST_ASSERT_EQUAL_UINT32(18u, (uint32_t)n);

    /* Two 128-bit UUIDs overflow the 31-octet legacy payload. */
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_uuid128(out, 0, sizeof out, k_uuid, 2, true));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_uuid128(out, 0, sizeof out, NULL, 1, true));
}

static void test_local_name(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    size_t n = ble_adv_ad_name(out, 0, sizeof out, "Akn", 3, true);
    static const uint8_t want[] = {0x04, 0x09, 'A', 'k', 'n'};
    TEST_ASSERT_EQUAL_UINT32(sizeof want, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);

    n = ble_adv_ad_name(out, 0, sizeof out, "St", 2, false);
    static const uint8_t want_short[] = {0x03, 0x08, 'S', 't'};
    TEST_ASSERT_EQUAL_UINT32(sizeof want_short, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_short, out, sizeof want_short);

    /* Empty name still emits the AD structure. */
    n = ble_adv_ad_name(out, 0, sizeof out, NULL, 0, true);
    static const uint8_t want_empty[] = {0x01, 0x09};
    TEST_ASSERT_EQUAL_UINT32(sizeof want_empty, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_empty, out, sizeof want_empty);

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_name(out, 0, sizeof out, NULL, 3, true));
    /* 29 octets of name fit exactly (31 total); 30 do not. */
    char name[31];
    memset(name, 'x', sizeof name);
    TEST_ASSERT_EQUAL_UINT32(31u, (uint32_t)ble_adv_ad_name(out, 0, sizeof out, name, 29, true));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_name(out, 0, sizeof out, name, 30, true));
}

static void test_manufacturer_and_service_data(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    const uint8_t data[] = {0x01, 0x02};
    size_t n = ble_adv_ad_mfg(out, 0, sizeof out, 0x004C, data, sizeof data);
    static const uint8_t want[] = {0x05, 0xFF, 0x4C, 0x00, 0x01, 0x02};
    TEST_ASSERT_EQUAL_UINT32(sizeof want, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);

    n = ble_adv_ad_mfg(out, 0, sizeof out, 0x1234, NULL, 0);
    static const uint8_t want_empty[] = {0x03, 0xFF, 0x34, 0x12};
    TEST_ASSERT_EQUAL_UINT32(sizeof want_empty, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_empty, out, sizeof want_empty);

    const uint8_t svc[] = {0x10, 0xF4};
    n = ble_adv_ad_service_data16(out, 0, sizeof out, BLE_EDDYSTONE_UUID, svc, sizeof svc);
    static const uint8_t want_svc[] = {0x05, 0x16, 0xAA, 0xFE, 0x10, 0xF4};
    TEST_ASSERT_EQUAL_UINT32(sizeof want_svc, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_svc, out, sizeof want_svc);

    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_mfg(out, 0, sizeof out, 0x004C, NULL, 1));
}

static void test_ibeacon_frame(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    size_t n = ble_adv_build_ibeacon(out, sizeof out, k_uuid, 0x1234, 0x5678, -59);
    static const uint8_t want[] = {
        0x02, 0x01, 0x06,                                     /* Flags */
        0x1A, 0xFF, 0x4C, 0x00, 0x02, 0x15,                   /* iBeacon header */
        0xE2, 0xC5, 0x6D, 0xB5, 0xDF, 0xFB, 0x48, 0xD2,       /* UUID, canonical order */
        0xB0, 0x60, 0xD0, 0xF5, 0xA7, 0x10, 0x96, 0xE0,
        0x12, 0x34, 0x56, 0x78, 0xC5,                         /* major, minor, tx power */
    };
    TEST_ASSERT_EQUAL_UINT32(sizeof want, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);

    /* AD structure alone is 27 octets; NULL UUID and tiny cap fail. */
    TEST_ASSERT_EQUAL_UINT32(27u, (uint32_t)ble_adv_ad_ibeacon(out, 0, sizeof out, k_uuid, 1, 2, 0));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_ibeacon(out, 0, sizeof out, NULL, 1, 2, 0));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_build_ibeacon(out, 20, k_uuid, 1, 2, 0));
}

static void test_eddystone_url(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    size_t n = ble_adv_build_eddystone_url(out, sizeof out, -20, "https://www.example.com/");
    static const uint8_t want[] = {
        0x02, 0x01, 0x06,                         /* Flags */
        0x0E, 0x16, 0xAA, 0xFE,                   /* Service Data, UUID 0xFEAA LE */
        0x10, 0xEC,                               /* Eddystone-URL, tx power -20 */
        0x01, 'e', 'x', 'a', 'm', 'p', 'l', 'e', 0x06, /* https://www. + .com/ */
    };
    TEST_ASSERT_EQUAL_UINT32(sizeof want, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);

    /* Other scheme and expansion codes. */
    n = ble_adv_ad_eddystone_url(out, 0, sizeof out, 0, "http://www.a.co.uk/");
    static const uint8_t want2[] = {0x08, 0x16, 0xAA, 0xFE, 0x10, 0x00, 0x00, 'a', 0x07};
    TEST_ASSERT_EQUAL_UINT32(sizeof want2, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want2, out, sizeof want2);

    /* ".org" without the slash is literal; only ".org/" has a reserved code. */
    n = ble_adv_ad_eddystone_url(out, 0, sizeof out, 0, "https://x.org");
    static const uint8_t want_lit[] = {0x0B, 0x16, 0xAA, 0xFE, 0x10, 0x00, 0x03, 'x',
                                       '.',  'o',  'r',  'g'};
    TEST_ASSERT_EQUAL_UINT32(sizeof want_lit, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_lit, out, sizeof want_lit);

    /* Unsupported scheme/character and overflow are refused. */
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_build_eddystone_url(out, sizeof out, 0, "ftp://x"));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_build_eddystone_url(out, sizeof out, 0,
                                                                       "https://a b"));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_build_eddystone_url(out, sizeof out, 0,
                                                                       "https://abcdefghijklmnopqrstuvwxyz.com"));
}

static void test_eddystone_uid(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    const uint8_t ns[10] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
    const uint8_t inst[6] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5};
    size_t n = ble_adv_build_eddystone_uid(out, sizeof out, -16, ns, inst);
    static const uint8_t want[] = {
        0x02, 0x01, 0x06,                         /* Flags */
        0x17, 0x16, 0xAA, 0xFE,                   /* Service Data, UUID 0xFEAA */
        0x00, 0xF0,                               /* UID frame, tx power -16 */
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
        0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5,
        0x00, 0x00,                               /* RFU */
    };
    TEST_ASSERT_EQUAL_UINT32(sizeof want, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_build_eddystone_uid(out, sizeof out, 0, NULL, inst));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_build_eddystone_uid(out, sizeof out, 0, ns, NULL));
}

/* Compose a full ADV_NONCONN_IND PDU and parse it with the receive dissector. */
static void test_roundtrip_through_akn_ble_parser(void)
{
    uint8_t ad[AKN_BLE_ADV_MAX];
    size_t n = ble_adv_ad_flags(ad, 0, sizeof ad, BLE_AD_FLAG_DEFAULT);
    n = ble_adv_ad_name(ad, n, sizeof ad, "Akn", 3, true);
    const uint16_t uuid = 0x180F;
    n = ble_adv_ad_uuid16(ad, n, sizeof ad, &uuid, 1, true);
    const uint8_t mfg[] = {0x01};
    n = ble_adv_ad_mfg(ad, n, sizeof ad, 0x004C, mfg, sizeof mfg);
    TEST_ASSERT_EQUAL_UINT32(17u, (uint32_t)n);

    static const uint8_t adv_a[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    uint8_t pdu[2u + 6u + AKN_BLE_ADV_MAX];
    pdu[0] = BLE_PDU_ADV_NONCONN_IND; /* TxAdd 0 (public) */
    pdu[1] = (uint8_t)(6u + n);
    memcpy(pdu + 2, adv_a, 6u);
    memcpy(pdu + 8, ad, n);

    ble_adv_t parsed;
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_parse(pdu, 2u + 6u + n, &parsed));
    TEST_ASSERT_TRUE(parsed.has_flags);
    TEST_ASSERT_EQUAL_HEX8(0x06, parsed.flags);
    TEST_ASSERT_TRUE(parsed.name_complete);
    TEST_ASSERT_EQUAL_UINT8(3u, parsed.name_len);
    TEST_ASSERT_EQUAL_MEMORY("Akn", parsed.name, 3u);
    TEST_ASSERT_TRUE(parsed.uuid16_complete);
    TEST_ASSERT_EQUAL_UINT8(2u, parsed.uuid16_len);
    TEST_ASSERT_EQUAL_HEX8(0x0F, parsed.uuid16[0]);
    TEST_ASSERT_EQUAL_HEX8(0x18, parsed.uuid16[1]);
    TEST_ASSERT_EQUAL_UINT8(3u, parsed.mfg_len); /* company LE + 0x01 */
    TEST_ASSERT_EQUAL_HEX8(0x4C, parsed.mfg[0]);
}

static void test_overflow_and_arguments(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    size_t n = ble_adv_ad_flags(out, 0, sizeof out, 0x06);
    /* Composing beyond 31 octets fails at the boundary, leaving earlier bytes. */
    char big[29];
    memset(big, 'x', sizeof big);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_name(out, n, sizeof out, big, 29, true));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_flags(NULL, 0, 31, 0x06));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_flags(out, 0, 1, 0x06));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_flags(out, 32, 31, 0x06));

    /* Cap larger than 31 still cannot exceed the legacy payload bound. */
    uint8_t huge[64];
    char too_big[30];
    memset(too_big, 'x', sizeof too_big);
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_adv_ad_name(huge, 0, sizeof huge, too_big, 30, true));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_flags);
    RUN_TEST(test_uuid16_list);
    RUN_TEST(test_uuid128_list);
    RUN_TEST(test_local_name);
    RUN_TEST(test_manufacturer_and_service_data);
    RUN_TEST(test_ibeacon_frame);
    RUN_TEST(test_eddystone_url);
    RUN_TEST(test_eddystone_uid);
    RUN_TEST(test_roundtrip_through_akn_ble_parser);
    RUN_TEST(test_overflow_and_arguments);
    return UNITY_END();
}
