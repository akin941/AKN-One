/*
 * test_ui_narrow_i2c.c — the I2C app on a 240x240 panel (TASKS.md AKN-1602): the scan list
 * with its hints, a 16-byte read and the register dump, on the fakes of test_ui_i2c.c. On 27
 * cells a hint keeps its device name, a result row its eight bytes (packed), a dump row eight
 * bytes instead of sixteen; the dump is 32 rows and scrolls nine at a time as on 320x240.
 */
#include <stdio.h>
#include <string.h>
#include "fake_lab.h"
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_input.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_i2c.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const akn_app_t app_i2c;
static const akn_app_t *const k_apps[] = {&app_i2c};
static bool s_ui_ready;

#define X AKN_THEME_TEXT_X
#define ROW_TEXT_Y(r)                                                                              \
    (int16_t)(AKN_THEME_STATUSBAR_H + (r) * AKN_THEME_ROW_H + AKN_THEME_ROW_TEXT_Y)

void setUp(void)
{
    hal_host_set_now_us(0);
    ui_port_i2c_reset();
    if (!s_ui_ready) {
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        s_ui_ready = true;
    }
}

void tearDown(void)
{
    (void)akn_ui_pop_to_root();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    akn_ui_tick();
}

static void presses(akn_key_t k, int n)
{
    for (int i = 0; i < n; i++) {
        press(k);
    }
}

static void start(void)
{
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("i2c"));
    akn_ui_tick();
}

static void test_home_and_the_scan_list(void)
{
    start();
    ui_port_narrow_assert_inside("home", true);
    ui_port_narrow_assert_row("home", 0, X, "Scan", NULL, true, false);
    ui_port_narrow_assert_row("home", 1, X, "Speed", "100 kHz", false, false);
    press(AKN_KEY_OK); /* Scan */
    TEST_ASSERT_TRUE(ui_port_log_contains("i2capp: scan 5 found"));
    ui_port_narrow_assert_inside("scan", true);
    ui_port_narrow_assert_row("scan", 0, X, "0x23", "may be BH1750", true, false);
    ui_port_narrow_assert_row("scan", 1, X, "0x3c", "may be SSD1306", false, false);
    ui_port_narrow_assert_row("scan", 2, X, "0x48", "may be ADS1115", false, false);
    ui_port_narrow_assert_row("scan", 3, X, "0x68", "may be DS3231", false, false);
    /* "may be BMP280-class (BMP/BME280)" is 32 cells: the device name stays */
    ui_port_narrow_assert_row("scan", 4, X, "0x76", "may be BMP280-class", false, false);
}

static void test_the_hints_keep_the_device_name(void)
{
    ui_port_i2c_eeprom(0x50, true);
    start();
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("scan_eeprom", true);
    ui_port_narrow_assert_row("scan_eeprom", 3, X, "0x50", "EEPROM or a module ID", false, false);
    ui_port_narrow_assert_row("scan_eeprom", 5, X, "0x76", "may be BMP280-class", false, false);
}

static void test_a_16_byte_read_keeps_every_byte(void)
{
    start();
    press(AKN_KEY_OK);
    presses(AKN_KEY_DOWN, 3);
    press(AKN_KEY_OK); /* device 0x68 */
    press(AKN_KEY_OK); /* Read */
    presses(AKN_KEY_DOWN, 3);
    presses(AKN_KEY_RIGHT, 15); /* Length 16 */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("i2capp: read 0x68 reg 0x00 len 16:"));
    ui_port_narrow_assert_inside("read_16", true);
    ui_port_narrow_assert_row("read_16", 3, X, "Length", "16", false, false);
    ui_port_narrow_assert_text("read_16", &gfx_font_mono16, X, ROW_TEXT_Y(5),
                               "Reads can change state", AKN_THEME_DISABLED,
                               AKN_THEME_BG); /* the note, shortened */
    /* "00 00 ... 00" spaced is 23 cells after a 9-cell label: the bytes are packed instead */
    ui_port_narrow_assert_row_in("read_16", 6, X, "Bytes 0-7", "0000000000000000",
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    ui_port_narrow_assert_row_in("read_16", 7, X, "Bytes 8-15", "0000000000000000",
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
}

static void test_the_dump_is_32_rows_of_8_and_scrolls_nine_at_a_time(void)
{
    start();
    press(AKN_KEY_OK);
    presses(AKN_KEY_DOWN, 3);
    press(AKN_KEY_OK);
    press(AKN_KEY_DOWN); /* Dump */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("dump_confirm", "Dump 0x68?",
                                 "Dump 0x68: reads 256 bytes. A read can change a device's state.",
                                 "OK: confirm  BACK: cancel");
    ui_port_reset_records();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("i2capp: dump 0x68 ok"));
    ui_port_narrow_assert_inside("dump", true);
    ui_port_narrow_assert_scrollbar("dump");
    ui_port_narrow_assert_row("dump", 0, X, "00", "0000000000000000", true, true);
    ui_port_narrow_assert_row("dump", 8, X, "40", "0000000000000000", false, true);
    /* the same nine rows as on 320x240: eight moves stay in the window, the ninth scrolls it */
    presses(AKN_KEY_DOWN, 8);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=8 \"40\""));
    ui_port_narrow_assert_row("dump", 0, X, "00", "0000000000000000", false, true);
    ui_port_narrow_assert_row("dump", 8, X, "40", "0000000000000000", true, true);
    press(AKN_KEY_DOWN);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=9 \"48\""));
    ui_port_narrow_assert_row("dump_scrolled", 0, X, "08", "0000000000000000", false, true);
    ui_port_narrow_assert_row("dump_scrolled", 8, X, "48", "0000000000000000", true, true);
    ui_port_narrow_assert_scrollbar("dump_scrolled");
    presses(AKN_KEY_DOWN, 22); /* the last row, 0xf8: 32 rows of eight */
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=31 \"f8\""));
    ui_port_narrow_assert_row("dump_end", 8, X, "f8", "0000000000000000", true, true);
    ui_port_narrow_assert_inside("dump_end", true);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_home_and_the_scan_list);
    RUN_TEST(test_the_hints_keep_the_device_name);
    RUN_TEST(test_a_16_byte_read_keeps_every_byte);
    RUN_TEST(test_the_dump_is_32_rows_of_8_and_scrolls_nine_at_a_time);
    return UNITY_END();
}
