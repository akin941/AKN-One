/*
 * test_hid_keymap.c — the USB-HID key map and reports (TASKS.md STARK-1201,
 * scripts/gen_hid_vectors.py): all 95 printable characters against the reference built from the
 * usage rows, every control byte and byte >= 0x7F refused, every key name and modifier in three
 * spellings, unknown names refused, and boot-keyboard reports byte-exact.
 */
#include <ctype.h>
#include <string.h>

#include "fake_hid_vectors.h"
#include "hid_keymap.h"
#include "hid_report.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_printable_ascii(void)
{
    for (unsigned i = 0u; i < 95u; i++) {
        hid_key_t k = {0u, false};
        char c = (char)(0x20u + i);
        TEST_ASSERT_TRUE_MESSAGE(hid_keymap_ascii(c, &k), "printable refused");
        TEST_ASSERT_EQUAL_HEX8_MESSAGE(k_hid_ascii[i].usage, k.usage, "usage");
        TEST_ASSERT_EQUAL_MESSAGE(k_hid_ascii[i].shift, k.shift, "shift");
    }
}

static void test_non_printable_refused(void)
{
    for (unsigned b = 0u; b < 256u; b++) {
        if (b >= 0x20u && b <= 0x7Eu) {
            continue;
        }
        hid_key_t k = {0xAAu, true};
        TEST_ASSERT_FALSE(hid_keymap_ascii((char)b, &k));
        TEST_ASSERT_EQUAL_HEX8(0xAAu, k.usage); /* untouched */
        TEST_ASSERT_TRUE(k.shift);
    }
}

static void spell(const char *name, char *lower, char *mixed)
{
    size_t n = strlen(name);
    for (size_t i = 0u; i < n; i++) {
        lower[i] = (char)tolower((unsigned char)name[i]);
        mixed[i] = (i % 2u) ? lower[i] : name[i];
    }
    lower[n] = '\0';
    mixed[n] = '\0';
}

static void test_names(void)
{
    for (size_t i = 0u; i < FAKE_HID_NAMES; i++) {
        char lower[16];
        char mixed[16];
        spell(k_hid_names[i].name, lower, mixed);
        const char *forms[3] = {k_hid_names[i].name, lower, mixed};
        for (unsigned f = 0u; f < 3u; f++) {
            uint8_t usage = 0xEEu;
            uint8_t mod = 0xEEu;
            TEST_ASSERT_TRUE_MESSAGE(hid_keymap_name(forms[f], strlen(forms[f]), &usage, &mod),
                                     k_hid_names[i].name);
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(k_hid_names[i].usage, usage, k_hid_names[i].name);
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(k_hid_names[i].mod, mod, k_hid_names[i].name);
        }
    }
}

static void test_name_uses_len_not_nul(void)
{
    uint8_t usage = 0u;
    uint8_t mod = 0u;
    TEST_ASSERT_TRUE(hid_keymap_name("TABLE", 3u, &usage, &mod)); /* "TAB" */
    TEST_ASSERT_EQUAL_HEX8(0x2Bu, usage);
    TEST_ASSERT_TRUE(hid_keymap_name("F1+", 2u, &usage, &mod));
    TEST_ASSERT_EQUAL_HEX8(0x3Au, usage);
}

static void test_unknown_names_refused(void)
{
    static const char *bad[] = {"F0", "F13", "F01", "FF",    "CTRLX",  "CTR", "ENTERR",   "+",
                                "-",  "!",   "a b", "LCTRL", "ESCAPE", "F1A", "\xC3\x84", "UPP"};
    for (size_t i = 0u; i < sizeof bad / sizeof bad[0]; i++) {
        uint8_t usage = 0x77u;
        uint8_t mod = 0x66u;
        TEST_ASSERT_FALSE_MESSAGE(hid_keymap_name(bad[i], strlen(bad[i]), &usage, &mod), bad[i]);
        TEST_ASSERT_EQUAL_HEX8(0x77u, usage);
        TEST_ASSERT_EQUAL_HEX8(0x66u, mod);
    }
    uint8_t usage = 0u;
    uint8_t mod = 0u;
    TEST_ASSERT_FALSE(hid_keymap_name("", 0u, &usage, &mod));
    TEST_ASSERT_FALSE(hid_keymap_name(NULL, 3u, &usage, &mod));
}

static void test_reports(void)
{
    for (size_t i = 0u; i < FAKE_HID_REPORTS; i++) {
        uint8_t r[HID_REPORT_BYTES];
        memset(r, 0xA5, sizeof r);
        hid_report_press(k_hid_reports[i].mods, k_hid_reports[i].usage, r);
        TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(k_hid_reports[i].report, r, HID_REPORT_BYTES,
                                             k_hid_reports[i].what);
    }
    uint8_t r[HID_REPORT_BYTES];
    static const uint8_t zero[HID_REPORT_BYTES] = {0};
    memset(r, 0xFF, sizeof r);
    hid_report_release(r);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(zero, r, HID_REPORT_BYTES);
}

static void test_ascii_report_round_trip(void)
{
    /* What a script's TEXT types: the shift flag becomes the Shift modifier bit. */
    for (unsigned i = 0u; i < 95u; i++) {
        hid_key_t k;
        TEST_ASSERT_TRUE(hid_keymap_ascii((char)(0x20u + i), &k));
        uint8_t r[HID_REPORT_BYTES];
        hid_report_press(k.shift ? HID_MOD_SHIFT : 0u, k.usage, r);
        TEST_ASSERT_EQUAL_HEX8(k_hid_ascii[i].shift ? 0x02u : 0x00u, r[0]);
        TEST_ASSERT_EQUAL_HEX8(0u, r[1]);
        TEST_ASSERT_EQUAL_HEX8(k_hid_ascii[i].usage, r[2]);
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_printable_ascii);
    RUN_TEST(test_non_printable_refused);
    RUN_TEST(test_names);
    RUN_TEST(test_name_uses_len_not_nul);
    RUN_TEST(test_unknown_names_refused);
    RUN_TEST(test_reports);
    RUN_TEST(test_ascii_report_round_trip);
    return UNITY_END();
}
