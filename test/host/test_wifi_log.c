/*
 * test_wifi_log.c — the Wi-Fi half of the survey file (TASKS.md STARK-1008,
 * docs/wifi-format.md): the lines in order from a survey and a wrapped capture
 * ring, the file names and their numbering, and the read-back checksum. Pure;
 * frames are built directly.
 */
#include <stdio.h>
#include <string.h>

#include "unity.h"
#include "wifi_log.h"

void setUp(void)
{}
void tearDown(void)
{}

static const uint8_t k_bssid_a[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_bssid_b[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x56};

static dot11_frame_t frame_on(uint8_t channel, const uint8_t *bssid)
{
    dot11_frame_t f;
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_BEACON;
    f.has_channel = true;
    f.channel = channel;
    f.addr3 = bssid;
    return f;
}

static wifi_capture_rec_t rec(uint8_t channel, const uint8_t *bssid, int8_t rssi, uint16_t seq)
{
    wifi_capture_rec_t r;
    memset(&r, 0, sizeof r);
    r.channel = channel;
    r.type = 0;
    r.subtype = 8;
    r.rssi = rssi;
    memcpy(r.bssid, bssid, 6);
    r.seq = seq;
    return r;
}

/* Reads every line into one buffer; returns the line count. */
static size_t all_lines(const wifi_log_src_t *src, char *buf, size_t cap)
{
    size_t lines = 0;
    size_t used = 0;
    uint32_t cursor = 0;
    char line[WIFI_LOG_LINE];
    for (;;) {
        size_t len = 0;
        TEST_ASSERT_EQUAL(STARK_OK, wifi_log_line(src, &cursor, line, sizeof line, &len));
        if (len == 0u) {
            return lines;
        }
        TEST_ASSERT_EQUAL_size_t(strlen(line), len);
        TEST_ASSERT_EQUAL_CHAR('\n', line[len - 1u]);
        TEST_ASSERT_TRUE(used + len < cap);
        memcpy(buf + used, line, len + 1u);
        used += len;
        lines++;
    }
}

static void test_lines_in_order(void)
{
    wifi_survey_t s;
    wifi_capture_t c;
    survey_init(&s);
    capture_init(&c);
    survey_set_channel(&s, 6);
    dot11_frame_t fa = frame_on(1, k_bssid_a);
    dot11_frame_t fb = frame_on(11, k_bssid_b);
    TEST_ASSERT_EQUAL(STARK_OK, survey_add(&s, &fa, -40));
    TEST_ASSERT_EQUAL(STARK_OK, survey_add(&s, &fb, -54));
    TEST_ASSERT_EQUAL(STARK_OK, survey_add(&s, &fa, -42));
    wifi_capture_rec_t r1 = rec(1, k_bssid_a, -40, 1);
    wifi_capture_rec_t r2 = rec(11, k_bssid_b, -54, 2);
    capture_push(&c, &r1);
    capture_push(&c, &r2);
    const wifi_log_src_t src = {.survey = &s, .capture = &c};
    char buf[1024];
    TEST_ASSERT_EQUAL_size_t(8, all_lines(&src, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("# stark-one wifi survey v1\n"
                             "wifi channel=6 aps=2 frames=3 captures=2/2\n"
                             "chan=1 frames=2 rssi=-42/-40/-42\n"
                             "chan=11 frames=1 rssi=-54/-54/-54\n"
                             "ap=00:11:22:33:44:55\n"
                             "ap=00:11:22:33:44:56\n"
                             "ch=1 t=0/8 rssi=-40 bssid=00:11:22:33:44:55 seq=1\n"
                             "ch=11 t=0/8 rssi=-54 bssid=00:11:22:33:44:56 seq=2\n",
                             buf);
}

static void test_empty_survey(void)
{
    wifi_survey_t s;
    wifi_capture_t c;
    survey_init(&s);
    capture_init(&c);
    const wifi_log_src_t src = {.survey = &s, .capture = &c};
    char buf[256];
    TEST_ASSERT_EQUAL_size_t(2, all_lines(&src, buf, sizeof buf));
    TEST_ASSERT_EQUAL_STRING("# stark-one wifi survey v1\n"
                             "wifi channel=0 aps=0 frames=0 captures=0/0\n",
                             buf);
}

/* A wrapped ring: the held summaries come oldest first. */
static void test_wrapped_ring_oldest_first(void)
{
    wifi_survey_t s;
    wifi_capture_t c;
    survey_init(&s);
    capture_init(&c);
    for (unsigned int i = 0; i < WIFI_CAPTURE_RING + 5u; i++) {
        wifi_capture_rec_t r = rec(6, k_bssid_a, -50, (uint16_t)i);
        capture_push(&c, &r);
    }
    const wifi_log_src_t src = {.survey = &s, .capture = &c};
    uint32_t cursor = 0;
    char line[WIFI_LOG_LINE];
    size_t len = 0;
    TEST_ASSERT_EQUAL(STARK_OK, wifi_log_line(&src, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(STARK_OK, wifi_log_line(&src, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL_STRING("wifi channel=0 aps=0 frames=0 captures=64/69\n", line);
    TEST_ASSERT_EQUAL(STARK_OK, wifi_log_line(&src, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL_STRING("ch=6 t=0/8 rssi=-50 bssid=00:11:22:33:44:55 seq=5\n", line);
    char last[WIFI_LOG_LINE];
    unsigned int n = 1;
    for (;;) {
        (void)snprintf(last, sizeof last, "%s", line);
        TEST_ASSERT_EQUAL(STARK_OK, wifi_log_line(&src, &cursor, line, sizeof line, &len));
        if (len == 0u) {
            break;
        }
        n++;
    }
    TEST_ASSERT_EQUAL_UINT(WIFI_CAPTURE_RING, n);
    TEST_ASSERT_EQUAL_STRING("ch=6 t=0/8 rssi=-50 bssid=00:11:22:33:44:55 seq=68\n", last);
}

/* The longest lines the cores can produce fit WIFI_LOG_LINE. */
static void test_extremes_fit(void)
{
    wifi_survey_t s;
    wifi_capture_t c;
    survey_init(&s);
    capture_init(&c);
    s.cur_channel = 14;
    s.bssid_count = WIFI_SURVEY_MAX_BSSIDS;
    for (size_t i = 0; i < WIFI_SURVEY_CHANNELS; i++) {
        s.chan[i] = (wifi_chan_stat_t){
            .frames = 0xFFFFFFFFu / 14u, .rssi_min = -128, .rssi_max = -128, .rssi_last = -128};
    }
    c.count = 0xFFFFFFFFu;
    c.head = 0;
    for (size_t i = 0; i < WIFI_CAPTURE_RING; i++) {
        c.rec[i] = rec(255, k_bssid_a, -128, 65535);
        c.rec[i].type = 255;
        c.rec[i].subtype = 255;
    }
    const wifi_log_src_t src = {.survey = &s, .capture = &c};
    static char buf[16384];
    TEST_ASSERT_EQUAL_size_t(2u + WIFI_SURVEY_CHANNELS + WIFI_SURVEY_MAX_BSSIDS + WIFI_CAPTURE_RING,
                             all_lines(&src, buf, sizeof buf));
}

static void test_rejects_bad_input(void)
{
    wifi_survey_t s;
    wifi_capture_t c;
    survey_init(&s);
    capture_init(&c);
    const wifi_log_src_t src = {.survey = &s, .capture = &c};
    const wifi_log_src_t half = {.survey = &s, .capture = NULL};
    char line[WIFI_LOG_LINE];
    uint32_t cursor = 0;
    size_t len = 0;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, wifi_log_line(NULL, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      wifi_log_line(&half, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, wifi_log_line(&src, NULL, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, wifi_log_line(&src, &cursor, NULL, sizeof line, &len));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, wifi_log_line(&src, &cursor, line, 16, &len));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, wifi_log_line(&src, &cursor, line, sizeof line, NULL));
    TEST_ASSERT_EQUAL_UINT32(0, cursor);
}

static void test_names(void)
{
    char name[WIFI_LOG_NAME_MAX];
    TEST_ASSERT_EQUAL(STARK_OK, wifi_log_name(42, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("wifi_0042.txt", name);
    TEST_ASSERT_EQUAL_UINT32(42, wifi_log_name_number(name));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, wifi_log_name(0, name, sizeof name));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, wifi_log_name(10000, name, sizeof name));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, wifi_log_name(1, name, sizeof name - 1u));

    TEST_ASSERT_EQUAL(STARK_OK, wifi_log_name_next(0, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("wifi_0001.txt", name);
    TEST_ASSERT_EQUAL(STARK_OK, wifi_log_name_next(41, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("wifi_0042.txt", name);
    TEST_ASSERT_EQUAL(STARK_OK, wifi_log_name_next(9998, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("wifi_9999.txt", name);
    TEST_ASSERT_EQUAL(STARK_ERR_NO_SPACE, wifi_log_name_next(9999, name, sizeof name));

    static const char *const k_not_ours[] = {
        "wifi_42.txt", "wifi_0042.log", "uart_0042.log", "wifi_00x2.txt", "wifi_0042.txt.tmp", "",
    };
    for (size_t i = 0; i < sizeof k_not_ours / sizeof k_not_ours[0]; i++) {
        TEST_ASSERT_EQUAL_UINT32(0, wifi_log_name_number(k_not_ours[i]));
    }
    TEST_ASSERT_EQUAL_UINT32(0, wifi_log_name_number(NULL));
}

/* FNV-1a 32: the published vectors, and chunking does not change the result. */
static void test_hash(void)
{
    TEST_ASSERT_EQUAL_HEX32(0x811C9DC5u, wifi_log_hash(WIFI_LOG_HASH_INIT, NULL, 0));
    TEST_ASSERT_EQUAL_HEX32(0xE40C292Cu, wifi_log_hash(WIFI_LOG_HASH_INIT, "a", 1));
    TEST_ASSERT_EQUAL_HEX32(0xBF9CF968u, wifi_log_hash(WIFI_LOG_HASH_INIT, "foobar", 6));
    uint32_t h = wifi_log_hash(WIFI_LOG_HASH_INIT, "foo", 3);
    TEST_ASSERT_EQUAL_HEX32(0xBF9CF968u, wifi_log_hash(h, "bar", 3));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_lines_in_order);
    RUN_TEST(test_empty_survey);
    RUN_TEST(test_wrapped_ring_oldest_first);
    RUN_TEST(test_extremes_fit);
    RUN_TEST(test_rejects_bad_input);
    RUN_TEST(test_names);
    RUN_TEST(test_hash);
    return UNITY_END();
}
