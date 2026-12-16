/*
 * test_hid_record.c — the USB-HID run record (TASKS.md STARK-1206, docs/hid-format.md): the four
 * lines byte-exact for a finished and an aborted run, the names hid_0001 … hid_9999 and every
 * malformed name, the hash against FNV-1a's published test values, and refused arguments.
 */
#include <string.h>

#include "hid_record.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void collect(const hid_record_src_t *src, char *all, size_t cap)
{
    uint32_t cursor = 0u;
    char line[HID_RECORD_LINE];
    all[0] = '\0';
    for (;;) {
        size_t len = 0u;
        TEST_ASSERT_EQUAL(STARK_OK, hid_record_line(src, &cursor, line, sizeof line, &len));
        if (len == 0u) {
            break;
        }
        TEST_ASSERT_EQUAL_size_t(strlen(line), len);
        TEST_ASSERT_TRUE(strlen(all) + len < cap);
        strcat(all, line);
    }
    TEST_ASSERT_EQUAL_UINT32(4u, cursor);
}

static void test_lines(void)
{
    char all[512];
    hid_record_src_t src = {
        "hello.txt", 41u, 0x0123abcdu, 3u, 19u, 0xdeadbeefu, {HID_END_DONE, 19u, 370u, 3u}};
    collect(&src, all, sizeof all);
    TEST_ASSERT_EQUAL_STRING("# stark-one hid run v1\n"
                             "script name=hello.txt bytes=41 hash=0x0123abcd lines=3 keys=19\n"
                             "run end=done keys=19 ms=370 line=3 stream=0xdeadbeef\n"
                             "-- end --\n",
                             all);
    src.outcome = (hid_outcome_t){HID_END_UNPLUG, 7u, 133u, 2u};
    collect(&src, all, sizeof all);
    TEST_ASSERT_NOT_NULL(strstr(all, "run end=unplug keys=7 ms=133 line=2 stream=0xdeadbeef\n"));
}

static void test_long_name_is_cut(void)
{
    char all[512];
    hid_record_src_t src = {
        "abcdefghijklmnopqrstuvwxyz0123456789", 1u, 0u, 1u, 0u, 0u, {HID_END_KEY, 0u, 0u, 0u}};
    collect(&src, all, sizeof all);
    TEST_ASSERT_NOT_NULL(strstr(all, "name=abcdefghijklmnopqrstuvwxyz012345 bytes"));
}

static void test_names(void)
{
    char name[HID_RECORD_NAME_MAX];
    TEST_ASSERT_EQUAL(STARK_OK, hid_record_name(1u, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("hid_0001.txt", name);
    TEST_ASSERT_EQUAL(STARK_OK, hid_record_name(9999u, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("hid_9999.txt", name);
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, hid_record_name(0u, name, sizeof name));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, hid_record_name(10000u, name, sizeof name));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, hid_record_name(1u, name, 12u));
    TEST_ASSERT_EQUAL_UINT32(42u, hid_record_name_number("hid_0042.txt"));
    static const char *bad[] = {"hid_042.txt",
                                "hid_00a2.txt",
                                "lf_0042.txt",
                                "hid_0042.TXT",
                                "hid_00420.txt",
                                "HID_0042.txt",
                                "",
                                "hid_0042.txtx"};
    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0u, hid_record_name_number(bad[i]), bad[i]);
    }
    TEST_ASSERT_EQUAL_UINT32(0u, hid_record_name_number(NULL));
    TEST_ASSERT_EQUAL(STARK_OK, hid_record_name_next(0u, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("hid_0001.txt", name);
    TEST_ASSERT_EQUAL(STARK_OK, hid_record_name_next(41u, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("hid_0042.txt", name);
    TEST_ASSERT_EQUAL(STARK_ERR_NO_SPACE, hid_record_name_next(9999u, name, sizeof name));
}

static void test_hash(void)
{
    /* FNV-1a 32-bit published values: "" -> 0x811c9dc5, "a" -> 0xe40c292c, "foobar" ->
     * 0xbf9cf968. */
    TEST_ASSERT_EQUAL_HEX32(0x811c9dc5u, hid_record_hash(HID_HASH_OFFSET, "", 0u));
    TEST_ASSERT_EQUAL_HEX32(0xe40c292cu, hid_record_hash(HID_HASH_OFFSET, "a", 1u));
    TEST_ASSERT_EQUAL_HEX32(0xbf9cf968u, hid_record_hash(HID_HASH_OFFSET, "foobar", 6u));
    uint32_t h = hid_record_hash(HID_HASH_OFFSET, "foo", 3u);
    TEST_ASSERT_EQUAL_HEX32(0xbf9cf968u, hid_record_hash(h, "bar", 3u));
}

static void test_arguments(void)
{
    hid_record_src_t src = {"x", 1u, 0u, 1u, 0u, 0u, {HID_END_DONE, 0u, 0u, 0u}};
    uint32_t cursor = 0u;
    char line[HID_RECORD_LINE];
    size_t len = 0u;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      hid_record_line(NULL, &cursor, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, hid_record_line(&src, NULL, line, sizeof line, &len));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, hid_record_line(&src, &cursor, line, 64u, &len));
    src.script = NULL;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      hid_record_line(&src, &cursor, line, sizeof line, &len));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_lines);
    RUN_TEST(test_long_name_is_cut);
    RUN_TEST(test_names);
    RUN_TEST(test_hash);
    RUN_TEST(test_arguments);
    return UNITY_END();
}
