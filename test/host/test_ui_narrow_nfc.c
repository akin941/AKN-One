/*
 * test_ui_narrow_nfc.c — the NFC app on a 240x240 panel (TASKS.md STARK-1602), on the fakes of
 * test_ui_nfc.c: a tag whose records are longer than a 27-cell row carries each on into a
 * second, indented row instead of losing its end.
 */
#include <stdio.h>
#include <string.h>
#include "ndef.h"
#include "stark_app.h"
#include "stark_caps.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_hal_host_control.h"
#include "stark_input.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_nfc.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const stark_app_t app_nfc;
static const stark_app_t *const k_apps[] = {&app_nfc};
static stark_nfc_read_t s_tag;

#define X STARK_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

/* A row of what the tag holds: information, in the disabled colour. */
static void info(size_t row, const char *label, const char *value)
{
    ui_port_narrow_assert_row_in("ntag_two_records", row, X, label, value, STARK_THEME_DISABLED,
                                 STARK_THEME_BG, false);
}

static void press(stark_key_t k)
{
    ui_port_short(k);
    stark_ui_tick();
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
    TEST_ASSERT_EQUAL(STARK_OK, stark_event_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_display_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_ui_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_init(k_apps, 1));
    stark_app_set_caps(STARK_CAP_NFC);
    ui_port_nfc_set_module(STARK_NFC_READY);
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_launch("nfc"));
    stark_ui_tick();
    ui_port_narrow_assert_inside("waiting", true);

    uint8_t p1[64];
    uint8_t p2[64];
    ndef_record_t recs[2];
    TEST_ASSERT_EQUAL(STARK_OK,
                      ndef_uri_make("https://example.com/stark", p1, sizeof p1, &recs[0]));
    TEST_ASSERT_EQUAL(STARK_OK, ndef_text_make("en", "STARK ONE lab", p2, sizeof p2, &recs[1]));
    make_tag(recs, 2);
    ui_port_nfc_set_tag(&s_tag);
    stark_ui_tick();
    ui_port_narrow_assert_inside("ntag_two_records", true);
    info(1, "UID", "04303B46515C67");
    info(2, "ATQA/SAK", "0044/00");
    /* "URI https://example.com/stark" is 29 cells: its end carries on, indented, below */
    info(4, "URI https://example.com/sta", NULL);
    info(5, "  rk", NULL);
    info(6, "Text en: STARK ONE lab", NULL);
    ui_port_narrow_assert_row("ntag_two_records", 7, X, "Write URI", NULL, true, false);
    press(STARK_KEY_BACK);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_long_records_carry_on_into_a_second_row);
    return UNITY_END();
}
