/*
 * test_storage_files_core.c — the Storage app's pure file-manager rules
 * (TASKS.md AKN-0018): sorting, name validity, size/space formatting,
 * directory/state wording, log-export naming and text-preview rules.
 */
#include <string.h>
#include "storage_files_core.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_sort_is_case_insensitive_and_total(void)
{
    fm_entry_t e[] = {
        {"beta.txt", 3}, {"Alpha.txt", 1}, {"alpha.txt", 2}, {"gamma.bin", 4}, {"a", 5},
    };
    fm_entry_sort(e, 5);
    TEST_ASSERT_EQUAL_STRING("a", e[0].name);
    TEST_ASSERT_EQUAL_STRING("Alpha.txt", e[1].name);
    TEST_ASSERT_EQUAL_STRING("alpha.txt", e[2].name); /* raw-name tie-break: A before a */
    TEST_ASSERT_EQUAL_STRING("beta.txt", e[3].name);
    TEST_ASSERT_EQUAL_STRING("gamma.bin", e[4].name);
    fm_entry_sort(NULL, 3);
}

static void test_name_rules(void)
{
    TEST_ASSERT_TRUE(fm_name_valid("a"));
    TEST_ASSERT_TRUE(fm_name_valid("ir_0001.sub"));
    TEST_ASSERT_TRUE(fm_name_valid("Log-2.TXT"));
    TEST_ASSERT_TRUE(fm_name_valid("abcdefghijklmnopqrstuvwxyz012345"));
    TEST_ASSERT_FALSE(fm_name_valid(NULL));
    TEST_ASSERT_FALSE(fm_name_valid(""));
    TEST_ASSERT_FALSE(fm_name_valid(".hidden"));
    TEST_ASSERT_FALSE(fm_name_valid("../etc"));
    TEST_ASSERT_FALSE(fm_name_valid("sp ace"));
    TEST_ASSERT_FALSE(fm_name_valid("abcdefghijklmnopqrstuvwxyz0123456"));
    TEST_ASSERT_FALSE(fm_name_valid("half.tmp"));
}

static void test_size_and_space_formatting(void)
{
    char b[32];
    fm_format_size(0, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("0 B", b);
    fm_format_size(999, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("999 B", b);
    fm_format_size(1024, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("1.0 KB", b);
    fm_format_size(1536, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("1.5 KB", b);
    fm_format_size(10485, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("10.2 KB", b);
    fm_format_size(1572864, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("1.5 MB", b);
    fm_format_space(48ull << 20, 64ull << 20, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("48.0/64.0 MB free", b);
    fm_format_space(512ull << 10, 1000ull << 10, b, sizeof b);
    TEST_ASSERT_EQUAL_STRING("512/1000 kB free", b);
    fm_format_size(10, NULL, 0);
    fm_format_space(0, 0, NULL, 0);
}

static void test_dir_and_storage_wording(void)
{
    TEST_ASSERT_EQUAL_STRING("captures", fm_dir_label(AKN_DIR_CAPTURES));
    TEST_ASSERT_EQUAL_STRING("logs", fm_dir_label(AKN_DIR_LOGS));
    TEST_ASSERT_EQUAL_STRING("apps", fm_dir_label(AKN_DIR_APPS));
    TEST_ASSERT_EQUAL_STRING("config", fm_dir_label(AKN_DIR_CONFIG));
    TEST_ASSERT_EQUAL_STRING("scripts", fm_dir_label(AKN_DIR_SCRIPTS));
    TEST_ASSERT_EQUAL_STRING("?", fm_dir_label((akn_dir_t)5));
    TEST_ASSERT_NULL(fm_storage_note(AKN_STORAGE_MOUNTED));
    TEST_ASSERT_EQUAL_STRING("storage exported over USB", fm_storage_note(AKN_STORAGE_EXPORTED));
    TEST_ASSERT_EQUAL_STRING("storage unavailable", fm_storage_note(AKN_STORAGE_ABSENT));
    TEST_ASSERT_EQUAL_STRING("storage unavailable", fm_storage_note(AKN_STORAGE_REMOVED));
    TEST_ASSERT_EQUAL_STRING("storage unavailable", fm_storage_note(AKN_STORAGE_EJECTED));
    TEST_ASSERT_EQUAL_STRING("storage unavailable", fm_storage_note(AKN_STORAGE_UNUSABLE));
}

static void test_export_names_round_trip(void)
{
    char name[32];
    TEST_ASSERT_TRUE(fm_export_name(1, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("export_0001.txt", name);
    TEST_ASSERT_EQUAL_UINT(1, fm_export_parse(name));
    TEST_ASSERT_TRUE(fm_export_name(9999, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("export_9999.txt", name);
    TEST_ASSERT_EQUAL_UINT(9999, fm_export_parse(name));
    TEST_ASSERT_FALSE(fm_export_name(0, name, sizeof name));
    TEST_ASSERT_FALSE(fm_export_name(10000, name, sizeof name));
    TEST_ASSERT_FALSE(fm_export_name(1, name, 8));
    TEST_ASSERT_EQUAL_UINT(0, fm_export_parse("export_0000.txt"));
    TEST_ASSERT_EQUAL_UINT(0, fm_export_parse("export_001.txt"));
    TEST_ASSERT_EQUAL_UINT(0, fm_export_parse("export_000a.txt"));
    TEST_ASSERT_EQUAL_UINT(0, fm_export_parse("akn.log"));
    TEST_ASSERT_EQUAL_UINT(0, fm_export_parse(NULL));
}

static void test_preview_text_wrap_and_binary(void)
{
    static fm_preview_t p;
    const char *text = "hello\nworld\r\n\nabcdefghij";
    fm_preview_build((const uint8_t *)text, strlen(text), (uint32_t)strlen(text), 4, &p);
    TEST_ASSERT_FALSE(p.binary);
    TEST_ASSERT_FALSE(p.truncated);
    TEST_ASSERT_EQUAL_size_t(8, p.count);
    TEST_ASSERT_EQUAL_STRING("hell", p.lines[0]);
    TEST_ASSERT_EQUAL_STRING("o", p.lines[1]);
    TEST_ASSERT_EQUAL_STRING("worl", p.lines[2]);
    TEST_ASSERT_EQUAL_STRING("d", p.lines[3]);
    TEST_ASSERT_EQUAL_STRING("", p.lines[4]);
    TEST_ASSERT_EQUAL_STRING("abcd", p.lines[5]);
    TEST_ASSERT_EQUAL_STRING("efgh", p.lines[6]);
    TEST_ASSERT_EQUAL_STRING("ij", p.lines[7]);
}

static void test_preview_binary_empty_and_truncated(void)
{
    static fm_preview_t p;
    const uint8_t bin[] = {'a', 'b', 0x00, 'c'};
    fm_preview_build(bin, sizeof bin, sizeof bin, 20, &p);
    TEST_ASSERT_TRUE(p.binary);
    TEST_ASSERT_EQUAL_size_t(0, p.count);
    const uint8_t ctrl[] = {'a', 0x01, 'b'};
    fm_preview_build(ctrl, sizeof ctrl, sizeof ctrl, 20, &p);
    TEST_ASSERT_TRUE(p.binary);
    fm_preview_build(NULL, 0, 0, 20, &p);
    TEST_ASSERT_FALSE(p.binary);
    TEST_ASSERT_EQUAL_size_t(0, p.count);
    const char *big = "one\ntwo\nthree\n";
    fm_preview_build((const uint8_t *)big, 8, 5000, 20, &p);
    TEST_ASSERT_TRUE(p.truncated);
    TEST_ASSERT_EQUAL_STRING("one", p.lines[0]);
    TEST_ASSERT_EQUAL_STRING("two", p.lines[1]);
    TEST_ASSERT_EQUAL_size_t(2, p.count);
    char tabbed[] = "a\tb";
    fm_preview_build((const uint8_t *)tabbed, 3, 3, 20, &p);
    TEST_ASSERT_EQUAL_STRING("a b", p.lines[0]);
}

static void test_preview_line_cap(void)
{
    static fm_preview_t p;
    static char many[400];
    for (size_t i = 0; i < sizeof many; i += 2) {
        many[i] = '\n';
        many[i + 1] = 'x';
    }
    fm_preview_build((const uint8_t *)many, sizeof many, sizeof many, 8, &p);
    TEST_ASSERT_TRUE(p.truncated);
    TEST_ASSERT_EQUAL_size_t(FM_PREVIEW_LINES, p.count);
    TEST_ASSERT_EQUAL_STRING("x", p.lines[1]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sort_is_case_insensitive_and_total);
    RUN_TEST(test_name_rules);
    RUN_TEST(test_size_and_space_formatting);
    RUN_TEST(test_dir_and_storage_wording);
    RUN_TEST(test_export_names_round_trip);
    RUN_TEST(test_preview_text_wrap_and_binary);
    RUN_TEST(test_preview_binary_empty_and_truncated);
    RUN_TEST(test_preview_line_cap);
    return UNITY_END();
}
