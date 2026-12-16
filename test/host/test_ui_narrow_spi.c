/*
 * test_ui_narrow_spi.c — the SPI app on a 240x240 panel (TASKS.md STARK-1602), on the fakes of
 * test_ui_spi.c: home, setup, the confirmation and a 32-byte answer whose hex rows keep all
 * eight bytes (packed when the spaced form does not fit 27 cells).
 */
#include <stdio.h>
#include <string.h>
#include "fake_lab.h"
#include "fake_module_catalog.h"
#include "stark_app.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_hal_host_control.h"
#include "stark_input.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_spi.h"
#include "unity.h"

extern const stark_app_t app_spi;
static const stark_app_t *const k_apps[] = {&app_spi};
static bool s_ui_ready;

#define X STARK_THEME_TEXT_X

void setUp(void)
{
    hal_host_set_now_us(0);
    ui_port_spi_reset();
    if (!s_ui_ready) {
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(STARK_OK, stark_event_init());
        TEST_ASSERT_EQUAL(STARK_OK, stark_display_init());
        TEST_ASSERT_EQUAL(STARK_OK, stark_ui_init());
        TEST_ASSERT_EQUAL(STARK_OK, stark_app_init(k_apps, 1));
        s_ui_ready = true;
    }
}

void tearDown(void)
{
    (void)stark_ui_pop_to_root();
}

static void press(stark_key_t k)
{
    ui_port_short(k);
    stark_ui_tick();
}

static void presses(stark_key_t k, int n)
{
    for (int i = 0; i < n; i++) {
        press(k);
    }
}

static void start(void)
{
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_launch("spi"));
    stark_ui_tick();
}

static void test_home_and_the_jedec_read(void)
{
    ui_port_spi_module(0, FAKE_MODULE_SPI_BREAKOUT);
    fake_lab_spi_device(FAKE_LAB_SPI_FLASH);
    start();
    ui_port_narrow_assert_inside("home", true);
    ui_port_narrow_assert_row("home", 0, X, "Slot 0", "SPI breakout", true, false);
    ui_port_narrow_assert_row("home", 1, X, "Slot 1", "no chip select", false, false);
    press(STARK_KEY_OK); /* setup of slot 0 */
    ui_port_narrow_assert_inside("setup", true);
    ui_port_narrow_assert_scrollbar("setup");
    ui_port_narrow_assert_row("setup", 0, X, "Clock", "1 MHz", true, true);
    ui_port_narrow_assert_row("setup", 2, X, "JEDEC ID", "9f + 3", false, true);
    ui_port_narrow_assert_row("setup", 8, X, "Byte", "1: 0x00", false, true);
    presses(STARK_KEY_DOWN, 11); /* Send */
    press(STARK_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Send SPI?\""));
    ui_port_narrow_assert_inside("confirm", true);
    press(STARK_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("spiapp: sent slot 0: rx 00 ef 40 18"));
    ui_port_narrow_assert_inside("result_jedec", true);
    ui_port_narrow_assert_row("result_jedec", 6, X, "Send", "ok", false, true);
    ui_port_narrow_assert_row("result_jedec", 8, X, "MISO 0-7", "00 ef 40 18", true, true);
}

static void test_a_32_byte_answer_keeps_every_byte(void)
{
    ui_port_spi_module(0, FAKE_MODULE_SPI_IRQ);
    fake_lab_spi_device(FAKE_LAB_SPI_ECHO);
    start();
    press(STARK_KEY_OK);
    presses(STARK_KEY_DOWN, 5);
    presses(STARK_KEY_RIGHT, 28); /* Bytes: 32 */
    presses(STARK_KEY_DOWN, 2 + 32);
    press(STARK_KEY_OK);
    press(STARK_KEY_OK);
    TEST_ASSERT_EQUAL_UINT(32, fake_lab_spi_last_len());
    ui_port_narrow_assert_inside("result_32_top", true);
    /* "00 9f 00 00 00 00 00 00" is 23 cells after an 8-cell label: packed, all eight bytes */
    ui_port_narrow_assert_row("result_32_top", 8, X, "MISO 0-7", "009f000000000000", true, true);
    presses(STARK_KEY_DOWN, 7);
    ui_port_narrow_assert_inside("result_32", true);
    ui_port_narrow_assert_row("result_32", 1, X, "MISO 0-7", "009f000000000000", false, true);
    ui_port_narrow_assert_row("result_32", 2, X, "Text 0-7", "........", false, true);
    ui_port_narrow_assert_row("result_32", 7, X, "MISO 24-31", "0000000000000000", false, true);
    ui_port_narrow_assert_row("result_32", 8, X, "Text 24-31", "........", true, true);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_home_and_the_jedec_read);
    RUN_TEST(test_a_32_byte_answer_keeps_every_byte);
    return UNITY_END();
}
