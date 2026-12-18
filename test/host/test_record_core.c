/*
 * test_record_core.c — host tests for the shared pure record helpers
 * (TASKS.md AKN-0039, ADR-0087): whitelisted record name rules and the
 * saved-survey parser shared by the Web UI and the Serial CLI.
 */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "akn_records.h"
#include "survey.h"

void setUp(void) {}
void tearDown(void) {}

static void test_whitelist_valid_names(void)
{
    akn_record_dir_t dir = AKN_RECORD_DIR_LOGS;
    TEST_ASSERT_TRUE(akn_record_name_valid("portal_0001.txt", &dir));
    TEST_ASSERT_EQUAL_INT(AKN_RECORD_DIR_CAPTURES, dir);
    TEST_ASSERT_TRUE(akn_record_name_valid("wps_result_0003.txt", &dir));
    TEST_ASSERT_EQUAL_INT(AKN_RECORD_DIR_CAPTURES, dir);
    TEST_ASSERT_TRUE(akn_record_name_valid("node_pmkid_0002.22000", &dir));
    TEST_ASSERT_EQUAL_INT(AKN_RECORD_DIR_CAPTURES, dir);
    TEST_ASSERT_TRUE(akn_record_name_valid("Home_1234_hs_0001.22000", &dir));
    TEST_ASSERT_EQUAL_INT(AKN_RECORD_DIR_CAPTURES, dir);
    TEST_ASSERT_TRUE(akn_record_name_valid("wifi_0041.txt", &dir));
    TEST_ASSERT_EQUAL_INT(AKN_RECORD_DIR_LOGS, dir);
    TEST_ASSERT_TRUE(akn_record_name_valid("uart_0001.log", &dir));
    TEST_ASSERT_EQUAL_INT(AKN_RECORD_DIR_LOGS, dir);
    /* dir_out is optional */
    TEST_ASSERT_TRUE(akn_record_name_valid("portal_0001.txt", NULL));
}

static void test_whitelist_rejects_bad_names(void)
{
    akn_record_dir_t dir;
    TEST_ASSERT_FALSE(akn_record_name_valid(NULL, &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("../portal_0001.txt", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("captures/portal_0001.txt", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("/etc/passwd", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("..\\portal_0001.txt", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("portal_0001.txt.tmp", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid(".portal_0001.txt", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("..22000", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("portal_0001.txt ", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("portal_0001.t%74", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("portal_\xc3\xbc.txt", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("akn.log", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("secret.txt", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("portal_0001.txt/", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("portal_.txt", &dir));
    TEST_ASSERT_FALSE(akn_record_name_valid("portal_1234567890123456789012345.txt", &dir));
    TEST_ASSERT_EQUAL_STRING("captures", akn_record_dir_name(AKN_RECORD_DIR_CAPTURES));
    TEST_ASSERT_EQUAL_STRING("logs", akn_record_dir_name(AKN_RECORD_DIR_LOGS));
}

typedef struct {
    const char *data;
    size_t len;
    size_t pos;
    size_t chunk;
} chunk_reader_t;

static akn_err_t chunk_read(void *ctx, char *buf, size_t cap, size_t *out_len)
{
    chunk_reader_t *r = ctx;
    size_t left = r->len - r->pos;
    size_t n = left < r->chunk ? left : r->chunk;
    if (n > cap) {
        n = cap;
    }
    memcpy(buf, r->data + r->pos, n);
    r->pos += n;
    *out_len = n;
    return AKN_OK;
}

static const char k_survey_text[] =
    "# akn-one wifi survey v2\n"
    "wifi channel=6 aps=2 frames=2 captures=0/0\n"
    "ap=00:11:22:33:44:55 ssid=4c61624e6574 channel=6 band=2.4 phy=11n "
    "rssi=-42/-42/-42 frames=1 first=0 last=0\n"
    "sec=00:11:22:33:44:55 label=WPA2-PSK group=CCMP ciphers=0x00000004 akms=0x00000002 "
    "pmf=10 wps=enabled open=0 wep=0 rsn=1 wpa=0 privacy=1 wps_cfg=1 wps_locked=0 "
    "wps_ver=10 wps_present=1 malformed=0x0\n"
    "ap=00:11:22:33:44:66 ssid=- channel=11 band=2.4 phy=unknown "
    "rssi=-70/-70/-70 frames=1 first=0 last=0\n"
    "sec=00:11:22:33:44:66 label=unknown group=NONE ciphers=0x00000000 akms=0x00000000 "
    "pmf=00 wps=absent open=0 wep=0 rsn=0 wpa=0 privacy=0 wps_cfg=0 wps_locked=0 "
    "wps_ver=0 wps_present=0 malformed=0x0\n";

static void parse_survey_chunks(const char *text, size_t len, size_t chunk,
                                akn_record_survey_t *out, akn_err_t *err)
{
    static wifi_survey_t work;
    chunk_reader_t r = {.data = text, .len = len, .pos = 0u, .chunk = chunk};
    *err = akn_record_survey_read(chunk_read, &r, "logs/wifi_0041.txt", out, &work,
                                  sizeof work);
}

static void test_survey_parse_rows(void)
{
    static akn_record_survey_t out;
    akn_err_t err;
    parse_survey_chunks(k_survey_text, strlen(k_survey_text), 7u, &out, &err);
    TEST_ASSERT_EQUAL(AKN_OK, err);
    TEST_ASSERT_TRUE(out.available);
    TEST_ASSERT_EQUAL_STRING("logs/wifi_0041.txt", out.source);
    TEST_ASSERT_EQUAL_UINT16(2u, out.count);
    TEST_ASSERT_EQUAL_STRING("LabNet", out.aps[0].ssid);
    TEST_ASSERT_FALSE(out.aps[0].hidden);
    TEST_ASSERT_EQUAL_STRING("00:11:22:33:44:55", out.aps[0].bssid);
    TEST_ASSERT_EQUAL_UINT8(6u, out.aps[0].channel);
    TEST_ASSERT_EQUAL_INT8(-42, out.aps[0].rssi);
    TEST_ASSERT_EQUAL_STRING("WPA2-PSK", out.aps[0].security);
    TEST_ASSERT_EQUAL_STRING("enabled", out.aps[0].wps);
    TEST_ASSERT_EQUAL_STRING("capable", out.aps[0].pmf);
    TEST_ASSERT_TRUE(out.aps[1].hidden);
    TEST_ASSERT_EQUAL_STRING("(hidden)", out.aps[1].ssid);
    TEST_ASSERT_EQUAL_UINT8(11u, out.aps[1].channel);
    TEST_ASSERT_EQUAL_INT8(-70, out.aps[1].rssi);
    TEST_ASSERT_EQUAL_STRING("unknown", out.aps[1].security);
    TEST_ASSERT_EQUAL_STRING("absent", out.aps[1].wps);
    TEST_ASSERT_EQUAL_STRING("n/a", out.aps[1].pmf);
}

static void test_survey_parse_no_ap_is_unavailable(void)
{
    static akn_record_survey_t out;
    const char *text = "# akn-one wifi survey v2\nwifi channel=0 aps=0 frames=0 captures=0/0\n";
    akn_err_t err;
    parse_survey_chunks(text, strlen(text), 64u, &out, &err);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, err);
    TEST_ASSERT_FALSE(out.available);
    TEST_ASSERT_EQUAL_UINT16(0u, out.count);
}

static void test_survey_parse_malformed_and_unterminated(void)
{
    static akn_record_survey_t out;
    const char *bad = "ap=zz\n";
    akn_err_t err;
    parse_survey_chunks(bad, strlen(bad), 64u, &out, &err);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, err);
    const char *no_nl =
        "ap=00:11:22:33:44:55 ssid=- channel=6 band=2.4 phy=unknown "
        "rssi=-42/-42/-42 frames=1 first=0 last=0";
    parse_survey_chunks(no_nl, strlen(no_nl), 64u, &out, &err);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, err);
    TEST_ASSERT_FALSE(out.available);
}

static void test_survey_parse_size_bound_and_bad_args(void)
{
    static char big[AKN_RECORD_SURVEY_MAX_BYTES + 64u];
    static wifi_survey_t work;
    static akn_record_survey_t out;
    memset(big, '\n', sizeof big);
    chunk_reader_t r = {.data = big, .len = sizeof big, .pos = 0u, .chunk = 128u};
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND,
                      akn_record_survey_read(chunk_read, &r, "logs/wifi_0001.txt", &out,
                                             &work, sizeof work));
    /* NULL args and undersized/misaligned scratch are refused */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_record_survey_read(NULL, &r, "x", &out, &work, sizeof work));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_record_survey_read(chunk_read, &r, NULL, &out, &work, sizeof work));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_record_survey_read(chunk_read, &r, "x", NULL, &work, sizeof work));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_record_survey_read(chunk_read, &r, "x", &out, &work, 4u));
    unsigned char raw[sizeof(wifi_survey_t) + 1u];
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      akn_record_survey_read(chunk_read, &r, "x", &out, raw + 1u,
                                             sizeof(wifi_survey_t)));
}

static akn_err_t fail_read(void *ctx, char *buf, size_t cap, size_t *out_len)
{
    (void)ctx;
    (void)buf;
    (void)cap;
    *out_len = 0u;
    return AKN_ERR_IO;
}

static void test_survey_parse_read_error(void)
{
    static wifi_survey_t work;
    static akn_record_survey_t out;
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND,
                      akn_record_survey_read(fail_read, NULL, "logs/wifi_0001.txt", &out,
                                             &work, sizeof work));
    TEST_ASSERT_FALSE(out.available);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_whitelist_valid_names);
    RUN_TEST(test_whitelist_rejects_bad_names);
    RUN_TEST(test_survey_parse_rows);
    RUN_TEST(test_survey_parse_no_ap_is_unavailable);
    RUN_TEST(test_survey_parse_malformed_and_unterminated);
    RUN_TEST(test_survey_parse_size_bound_and_bad_args);
    RUN_TEST(test_survey_parse_read_error);
    return UNITY_END();
}
