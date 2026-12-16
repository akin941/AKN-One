/*
 * test_lf_log.c — the LF read file (TASKS.md STARK-1106, docs/lf-format.md): the lines in order
 * for an EM4100 tag, a HID card, no tag, a scan with a thermometer and an iButton, no scan; the
 * worst-case widths; the names, their numbering and the checksum.
 */
#include <stdio.h>
#include <string.h>

#include "lf_log.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static char s_text[1024];

/* All the lines of a source into s_text; the line count. */
static unsigned render(const lf_log_src_t *src)
{
    uint32_t cur = 0;
    char line[LF_LOG_LINE];
    size_t len = 0;
    unsigned lines = 0;
    s_text[0] = '\0';
    for (;;) {
        TEST_ASSERT_EQUAL(STARK_OK, lf_log_line(src, &cur, line, sizeof line, &len));
        if (len == 0u) {
            return lines;
        }
        TEST_ASSERT_LESS_THAN(LF_LOG_LINE, len);
        TEST_ASSERT_EQUAL_CHAR('\n', line[len - 1u]);
        TEST_ASSERT_EQUAL(len, strlen(line));
        strncat(s_text, line, sizeof s_text - strlen(s_text) - 1u);
        lines++;
    }
}

static void test_em4100_and_no_scan(void)
{
    lf_tag_t t;
    memset(&t, 0, sizeof t);
    t.kind = LF_TAG_EM4100;
    t.em.version = 0x5A;
    t.em.id = 0x12345678u;
    t.em.rate = 64;
    t.em.frames = 3;
    lf_log_src_t src = {&t, NULL, 0, 0};
    TEST_ASSERT_EQUAL(4u, render(&src));
    TEST_ASSERT_EQUAL_STRING("# stark-one lf read v1\n"
                             "tag em4100 version=0x5a id=0x12345678 rate=64 frames=3\n"
                             "onewire none\n"
                             "-- end --\n",
                             s_text + 0);
}

static void test_hid_h10301_and_other_lengths(void)
{
    lf_tag_t t;
    memset(&t, 0, sizeof t);
    t.kind = LF_TAG_HID;
    t.hid.bits = 26;
    t.hid.h10301 = true;
    t.hid.facility = 118;
    t.hid.card = 1603;
    t.hid.frames = 2;
    lf_log_src_t src = {&t, NULL, 0, 0};
    (void)render(&src);
    TEST_ASSERT_NOT_NULL(strstr(s_text, "tag hid bits=26 facility=118 card=1603 frames=2\n"));
    t.hid.h10301 = false;
    t.hid.bits = 30;
    t.hid.data = 0x2042345678ull;
    (void)render(&src);
    TEST_ASSERT_NOT_NULL(strstr(s_text, "tag hid bits=30 data=0x02042345678 frames=2\n"));
}

static void test_no_tag_and_a_scan(void)
{
    lf_ow_dev_t d[2];
    memset(d, 0, sizeof d);
    static const uint8_t therm[8] = {0x28, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77};
    static const uint8_t ibtn[8] = {0x01, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0xA6, 0xA7};
    memcpy(d[0].rom, therm, 8);
    d[0].has_temp = true;
    d[0].temp.c16 = 401; /* 25.0625 */
    d[0].temp.resolution = 12;
    memcpy(d[1].rom, ibtn, 8);
    lf_log_src_t src = {NULL, d, 2, 1};
    TEST_ASSERT_EQUAL(6u, render(&src));
    TEST_ASSERT_EQUAL_STRING("# stark-one lf read v1\n"
                             "tag none\n"
                             "onewire devices=2\n"
                             "dev rom=28-665544332211-77 family=DS18B20 temp=25.0625 res=12\n"
                             "dev rom=01-a6a5a4a3a2a1-a7 family=DS1990A\n"
                             "-- end --\n",
                             s_text + 0);
}

static void test_negative_and_failed_and_unknown(void)
{
    lf_ow_dev_t d[3];
    memset(d, 0, sizeof d);
    d[0].rom[0] = 0x28;
    d[0].has_temp = true;
    d[0].temp.c16 = -880; /* -55.0000 */
    d[0].temp.resolution = 9;
    d[1].rom[0] = 0x28;
    d[1].temp_failed = true;
    d[2].rom[0] = 0x7F;
    d[2].has_temp = true;
    d[2].temp.c16 = -1; /* -0.0625 */
    d[2].temp.resolution = 12;
    lf_log_src_t src = {NULL, d, 3, 1};
    (void)render(&src);
    TEST_ASSERT_NOT_NULL(strstr(s_text, "family=DS18B20 temp=-55.0000 res=9\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_text, "family=DS18B20 temp=failed\n"));
    TEST_ASSERT_NOT_NULL(strstr(s_text, "family=unknown temp=-0.0625 res=12\n"));
}

static void test_empty_scan_and_bad_args(void)
{
    lf_log_src_t src = {NULL, NULL, 0, 1};
    TEST_ASSERT_EQUAL(4u, render(&src));
    TEST_ASSERT_NOT_NULL(strstr(s_text, "onewire devices=0\n"));
    uint32_t cur = 0;
    char line[LF_LOG_LINE];
    size_t len = 0;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, lf_log_line(NULL, &cur, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, lf_log_line(&src, &cur, line, 10u, &len));
    lf_log_src_t bad = {NULL, NULL, 2, 1};
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, lf_log_line(&bad, &cur, line, sizeof line, &len));
}

static void test_names_and_hash(void)
{
    char name[LF_LOG_NAME_MAX];
    TEST_ASSERT_EQUAL(STARK_OK, lf_log_name(42u, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("lf_0042.txt", name);
    TEST_ASSERT_EQUAL(42u, lf_log_name_number("lf_0042.txt"));
    TEST_ASSERT_EQUAL(0u, lf_log_name_number("wifi_0042.txt"));
    TEST_ASSERT_EQUAL(0u, lf_log_name_number("lf_00a2.txt"));
    TEST_ASSERT_EQUAL(0u, lf_log_name_number("lf_0042.log"));
    TEST_ASSERT_EQUAL(0u, lf_log_name_number(NULL));
    TEST_ASSERT_EQUAL(STARK_OK, lf_log_name_next(0u, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("lf_0001.txt", name);
    TEST_ASSERT_EQUAL(STARK_ERR_NO_SPACE, lf_log_name_next(9999u, name, sizeof name));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, lf_log_name(0u, name, sizeof name));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, lf_log_name(1u, name, 5u));
    /* FNV-1a reference values: "" and "a". */
    TEST_ASSERT_EQUAL_HEX32(0x811c9dc5u, lf_log_hash(LF_LOG_HASH_INIT, "", 0));
    TEST_ASSERT_EQUAL_HEX32(0xe40c292cu, lf_log_hash(LF_LOG_HASH_INIT, "a", 1));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_em4100_and_no_scan);
    RUN_TEST(test_hid_h10301_and_other_lengths);
    RUN_TEST(test_no_tag_and_a_scan);
    RUN_TEST(test_negative_and_failed_and_unknown);
    RUN_TEST(test_empty_scan_and_bad_args);
    RUN_TEST(test_names_and_hash);
    return UNITY_END();
}
