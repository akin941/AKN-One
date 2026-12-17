/*
 * test_ble_svc.c — the pure BLE analysis step (TASKS.md AKN-1006,
 * ADR-0027/0029): advertising reports fold into a bounded device list, names
 * read from the AD payload. Pure; reports are built directly.
 */
#include <string.h>

#include "ble_svc.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static const uint8_t k_addr_a[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_addr_b[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF};
/* AD payload: Flags + Complete Local Name "Akn". */
static const uint8_t k_ad_akn[] = {0x02, 0x01, 0x06, 0x04, 0x09, 'A', 'k', 'n'};

static void test_counts_a_device(void)
{
    ble_svc_t s;
    ble_svc_init(&s);
    TEST_ASSERT_EQUAL(AKN_OK,
                      ble_svc_on_report(&s, k_addr_a, 1, -55, k_ad_akn, sizeof k_ad_akn));
    TEST_ASSERT_EQUAL_UINT16(1, s.count);
    TEST_ASSERT_EQUAL_UINT32(1, s.reports);
    TEST_ASSERT_EQUAL_MEMORY(k_addr_a, s.dev[0].addr, 6);
    TEST_ASSERT_EQUAL_INT8(-55, s.dev[0].rssi_last);
    TEST_ASSERT_EQUAL_UINT8(3, s.dev[0].name_len);
    TEST_ASSERT_EQUAL_MEMORY("Akn", s.dev[0].name, 3);

    /* Same address again: still one device, two reports, RSSI refreshed. */
    TEST_ASSERT_EQUAL(AKN_OK,
                      ble_svc_on_report(&s, k_addr_a, 1, -60, k_ad_akn, sizeof k_ad_akn));
    TEST_ASSERT_EQUAL_UINT16(1, s.count);
    TEST_ASSERT_EQUAL_UINT32(2, s.reports);
    TEST_ASSERT_EQUAL_INT8(-60, s.dev[0].rssi_last);

    /* A second address: two devices. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_on_report(&s, k_addr_b, 0, -70, NULL, 0));
    TEST_ASSERT_EQUAL_UINT16(2, s.count);
    TEST_ASSERT_EQUAL_UINT8(0, s.dev[1].name_len); /* no AD, no name */
}

static void test_bounded_table(void)
{
    ble_svc_t s;
    ble_svc_init(&s);
    for (unsigned int i = 0; i < BLE_SVC_MAX_DEVICES + 8u; i++) {
        uint8_t addr[6] = {0x10, 0x20, 0x30, 0x40, (uint8_t)(i >> 8), (uint8_t)i};
        TEST_ASSERT_EQUAL(AKN_OK, ble_svc_on_report(&s, addr, 1, -50, NULL, 0));
    }
    TEST_ASSERT_EQUAL_UINT16(BLE_SVC_MAX_DEVICES, s.count);
    TEST_ASSERT_EQUAL_UINT32(BLE_SVC_MAX_DEVICES + 8u, s.reports);
}

static void test_rejects_bad_input(void)
{
    ble_svc_t s;
    ble_svc_init(&s);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_svc_on_report(&s, NULL, 1, -50, NULL, 0));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_svc_on_report(&s, k_addr_a, 1, -50, NULL, 10));
    TEST_ASSERT_EQUAL_UINT16(0, s.count);
}

/* AKN-1008: the BLE half of the survey file, line by line. */
static void test_file_lines(void)
{
    ble_svc_t s;
    ble_svc_init(&s);
    TEST_ASSERT_EQUAL(AKN_OK,
                      ble_svc_on_report(&s, k_addr_a, 1, -55, k_ad_akn, sizeof k_ad_akn));
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_on_report(&s, k_addr_b, 0, -70, NULL, 0));
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_on_report(&s, k_addr_b, 0, -71, NULL, 0));
    static const char *const k_want[] = {
        "ble devices=2 reports=3\n",
        "dev=55:44:33:22:11:00 type=1 rssi=-55 name=Akn\n",
        "dev=ff:ee:dd:cc:bb:aa type=0 rssi=-71 name=-\n",
    };
    char line[BLE_SVC_LINE];
    uint32_t cursor = 0;
    size_t len = 0;
    for (size_t i = 0; i < sizeof k_want / sizeof k_want[0]; i++) {
        TEST_ASSERT_EQUAL(AKN_OK, ble_svc_line(&s, &cursor, line, sizeof line, &len));
        TEST_ASSERT_EQUAL_STRING(k_want[i], line);
        TEST_ASSERT_EQUAL_size_t(strlen(k_want[i]), len);
    }
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_line(&s, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL_size_t(0, len);
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_line(&s, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL_size_t(0, len); /* stays at the end */

    /* An empty list is the summary line alone. */
    ble_svc_init(&s);
    cursor = 0;
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_line(&s, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL_STRING("ble devices=0 reports=0\n", line);
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_line(&s, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL_size_t(0, len);
}

static void test_names_are_printable(void)
{
    ble_device_t d;
    memset(&d, 0, sizeof d);
    char out[BLE_SVC_NAME_MAX + 1u];
    ble_svc_name_str(&d, out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("-", out);
    static const uint8_t k_raw[] = {'a', ' ', '\n', 0x7F, 0xC3, 'z'};
    memcpy(d.name, k_raw, sizeof k_raw);
    d.name_len = sizeof k_raw;
    ble_svc_name_str(&d, out, sizeof out);
    TEST_ASSERT_EQUAL_STRING("a....z", out);
    /* A full 29-octet name fits with its NUL; the longest line fits BLE_SVC_LINE. */
    memset(d.name, 'N', BLE_SVC_NAME_MAX);
    d.name_len = BLE_SVC_NAME_MAX;
    d.rssi_last = -128;
    d.addr_type = 255;
    ble_svc_t s;
    ble_svc_init(&s);
    s.dev[0] = d;
    s.count = 1;
    char line[BLE_SVC_LINE];
    uint32_t cursor = 1;
    size_t len = 0;
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_line(&s, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL_size_t(strlen(line), len);
    TEST_ASSERT_EQUAL_CHAR('\n', line[len - 1u]);
    char addr[BLE_SVC_ADDR_STR];
    ble_svc_addr_str(k_addr_b, addr, sizeof addr);
    TEST_ASSERT_EQUAL_STRING("ff:ee:dd:cc:bb:aa", addr);
}

static void test_line_rejects_bad_input(void)
{
    ble_svc_t s;
    ble_svc_init(&s);
    char line[BLE_SVC_LINE];
    uint32_t cursor = 0;
    size_t len = 0;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_svc_line(NULL, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_svc_line(&s, NULL, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_svc_line(&s, &cursor, NULL, sizeof line, &len));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_svc_line(&s, &cursor, line, sizeof line, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_svc_line(&s, &cursor, line, 10, &len));
    TEST_ASSERT_EQUAL_UINT32(0, cursor);
}

/* Timestamped reports keep last-seen, count and the latest AD payload. */
static void test_report_at_keeps_time_count_and_ad(void)
{
    ble_svc_t s;
    ble_svc_init(&s);
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_on_report_at(&s, k_addr_a, 1, -55, k_ad_akn,
                                                   sizeof k_ad_akn, 1500u));
    TEST_ASSERT_EQUAL_UINT32(1500u, s.dev[0].last_seen_ms);
    TEST_ASSERT_EQUAL_UINT32(1u, s.dev[0].seen_count);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)sizeof k_ad_akn, s.dev[0].ad_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ad_akn, s.dev[0].ad, sizeof k_ad_akn);

    TEST_ASSERT_EQUAL(AKN_OK,
                      ble_svc_on_report_at(&s, k_addr_a, 1, -61, NULL, 0u, 4200u));
    TEST_ASSERT_EQUAL_UINT32(4200u, s.dev[0].last_seen_ms);
    TEST_ASSERT_EQUAL_UINT32(2u, s.dev[0].seen_count);
    TEST_ASSERT_EQUAL_UINT8((uint8_t)sizeof k_ad_akn, s.dev[0].ad_len);
    TEST_ASSERT_EQUAL_INT8(-61, s.dev[0].rssi_last);

    /* An oversized payload is clamped, never overflowing the device record. */
    uint8_t big[48];
    memset(big, 0xAB, sizeof big);
    TEST_ASSERT_EQUAL(AKN_OK, ble_svc_on_report_at(&s, k_addr_b, 0, -70, big, sizeof big, 5000u));
    TEST_ASSERT_EQUAL_UINT8(BLE_SVC_AD_MAX, s.dev[1].ad_len);
    TEST_ASSERT_EQUAL_UINT32(5000u, s.dev[1].last_seen_ms);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      ble_svc_on_report_at(&s, NULL, 0, 0, NULL, 0, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      ble_svc_on_report_at(&s, k_addr_a, 0, 0, NULL, 4, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_svc_on_report_at(NULL, k_addr_a, 0, 0, NULL, 0, 0u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_file_lines);
    RUN_TEST(test_names_are_printable);
    RUN_TEST(test_line_rejects_bad_input);
    RUN_TEST(test_counts_a_device);
    RUN_TEST(test_bounded_table);
    RUN_TEST(test_rejects_bad_input);
    RUN_TEST(test_report_at_keeps_time_count_and_ad);
    return UNITY_END();
}
