/*
 * test_ui_narrow_nfc.c — the NFC app on a 240x240 panel (TASKS.md AKN-1602), on the fakes of
 * test_ui_nfc.c: a tag whose records are longer than a 27-cell row carries each on into a
 * second, indented row instead of losing its end.
 */
#include <stdio.h>
#include <string.h>
#include "ndef.h"
#include "akn_app.h"
#include "akn_caps.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_input.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_nfc.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_nfc;
static const akn_app_t *const k_apps[] = {&app_nfc};
static akn_nfc_read_t s_tag;

#define X AKN_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

/* A row of what the tag holds: information, in the disabled colour. */
static void info_s(const char *screen, size_t row, const char *label, const char *value,
                   bool scrollbar)
{
    ui_port_narrow_assert_row_in(screen, row, X, label, value, AKN_THEME_DISABLED, AKN_THEME_BG,
                                 scrollbar);
}

static void info(size_t row, const char *label, const char *value)
{
    info_s("ntag_two_records", row, label, value, true);
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    akn_ui_tick();
}

/* An NTAG213-like tag with the given records (as test_ui_nfc.c makes it). */
static void make_tag(const ndef_record_t *recs, size_t n)
{
    memset(&s_tag, 0, sizeof s_tag);
    static const uint8_t uid[] = {0x04, 0x30, 0x3B, 0x46, 0x51, 0x5C, 0x67};
    memcpy(s_tag.tag.uid, uid, sizeof uid);
    s_tag.tag.uid_len = sizeof uid;
    s_tag.tag.atqa = 0x0044;
    s_tag.tag.sak = 0x00;
    s_tag.tag.tech = NFC_TECH_NTAG213;
    s_tag.tag.pages = 45;
    s_tag.writable = true;
    s_tag.ndef_capacity = 141;
    s_tag.ndef_present = true;
    s_tag.ndef_len = (uint16_t)ndef_encode(recs, n, s_tag.ndef, sizeof s_tag.ndef);
}

static void test_long_records_carry_on_into_a_second_row(void)
{
    hal_host_set_now_us(0);
    ui_port_nfc_reset();
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    akn_app_set_caps(AKN_CAP_NFC);
    ui_port_nfc_set_module(AKN_NFC_READY);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("nfc"));
    akn_ui_tick();
    ui_port_narrow_assert_inside("waiting", true);

    uint8_t p1[64];
    uint8_t p2[64];
    ndef_record_t recs[2];
    TEST_ASSERT_EQUAL(AKN_OK,
                      ndef_uri_make("https://example.com/akn", p1, sizeof p1, &recs[0]));
    TEST_ASSERT_EQUAL(AKN_OK, ndef_text_make("en", "AKN ONE lab", p2, sizeof p2, &recs[1]));
    make_tag(recs, 2);
    ui_port_nfc_set_tag(&s_tag);
    akn_ui_tick();
    ui_port_narrow_assert_inside("ntag_two_records", true);
    info(0, "Type", "NTAG213 (Type 2)");
    info(1, "UID (7 B)", "04303B46515C67");
    info(2, "ATQA/SAK", "0044/00");
    info(3, "Size", "45 pages");
    info(4, "NDEF cap", "141 B");
    char ndef_len[16];
    (void)snprintf(ndef_len, sizeof ndef_len, "%u B", (unsigned)s_tag.ndef_len);
    info(5, "NDEF", ndef_len);
    /* "URI https://example.com/akn" is 27 cells: it fits on one row */
    info(6, "URI https://example.com/akn", NULL);
    info(7, "Text en: AKN ONE lab", NULL);
    ui_port_narrow_assert_row("ntag_two_records", 8, X, "Write URI", NULL, true, true);

    /* A too-large write is refused and the view reports it in its Status row. */
    ui_port_nfc_write_outcome(AKN_ERR_NO_SPACE, AKN_OK);
    press(AKN_KEY_OK); /* Write URI: selection is already on it */
    press(AKN_KEY_OK); /* first payload */
    press(AKN_KEY_OK); /* confirm */
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: write failed:"));
    /* The Status row moved the selection down one, so the list scrolls by one. */
    info(3, "Status", "write: too big");
    info(4, "NDEF cap", "141 B");
    info(6, "URI https://example.com/akn", NULL);

    /* Classic card: MIFARE tools only, plus the two honesty notices. */
    memset(&s_tag, 0, sizeof s_tag);
    static const uint8_t uid4[] = {0xDE, 0xAD, 0xBE, 0xEF};
    memcpy(s_tag.tag.uid, uid4, sizeof uid4);
    s_tag.tag.uid_len = sizeof uid4;
    s_tag.tag.atqa = 0x0004;
    s_tag.tag.sak = 0x08;
    s_tag.tag.tech = NFC_TECH_CLASSIC_1K;
    ui_port_nfc_set_tag(&s_tag);
    akn_ui_tick();
    ui_port_narrow_assert_inside("classic_view", true);
    info_s("classic_view", 0, "Type", "MIFARE Classic 1K", false);
    info_s("classic_view", 1, "UID (4 B)", "DEADBEEF", false);
    info_s("classic_view", 2, "ATQA/SAK", "0004/08", false);
    info_s("classic_view", 3, "Size", "64 blocks", false);
    press(AKN_KEY_OK); /* MIFARE tools is the only selectable row */
    akn_ui_tick();
    ui_port_narrow_assert_inside("classic_mifare", true);
    ui_port_narrow_assert_row("classic_mifare", 0, X, "Dump sectors", NULL, true, true);
    ui_port_narrow_assert_row_in("classic_mifare", 1, X, "No card emulation (MFRC522)", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, true);
    ui_port_narrow_assert_row_in("classic_mifare", 2, X, "Nested/hardnested: PC only", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, true);
    press(AKN_KEY_BACK);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_long_records_carry_on_into_a_second_row);
    return UNITY_END();
}
