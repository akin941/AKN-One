/*
 * test_ui_narrow_gpio.c — the GPIO app on a 240x240 panel (TASKS.md STARK-1602), on the fakes of
 * test_ui_gpio.c: the pin list, an input pin and its Measure row, whose result keeps its
 * frequency and duty in the short form when the long one does not fit 27 cells.
 */
#include <stdio.h>
#include <string.h>
#include "fake_lab.h"
#include "stark_app.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_hal_host_control.h"
#include "stark_input.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_port.h"
#include "ui_port_gpio.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const stark_app_t app_gpio;
static const stark_app_t *const k_apps[] = {&app_gpio};
static bool s_ui_ready;

#define X STARK_THEME_TEXT_X

void setUp(void)
{
    hal_host_set_now_us(0);
    ui_port_gpio_reset();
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
    ui_port_worker_inline(false);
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
    ui_port_worker_inline(true);
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_launch("gpio"));
    stark_ui_tick();
}

static void test_the_pin_list(void)
{
    start();
    TEST_ASSERT_TRUE(ui_port_log_contains("gpioapp: home 38 39 40 41 42"));
    ui_port_narrow_assert_inside("home", true);
    ui_port_narrow_assert_row("home", 0, X, "38 LAB_UART_TX", "Hi-Z", true, false);
    ui_port_narrow_assert_row("home", 3, X, "41 MOD0_IRQ0", "Hi-Z", false, false);
    ui_port_narrow_assert_row("home", 4, X, "42 MOD0_IRQ1", "Hi-Z", false, false);
}

static void measure(uint32_t hz, uint8_t duty)
{
    fake_lab_ext(39, FAKE_LAB_EXT_SQUARE, hz, duty);
    press(STARK_KEY_OK);
    stark_ui_tick(); /* the worker's note */
}

static void test_the_measure_row_keeps_frequency_and_duty(void)
{
    start();
    press(STARK_KEY_DOWN);
    press(STARK_KEY_OK);        /* pin 39 */
    press(STARK_KEY_RIGHT);     /* input */
    presses(STARK_KEY_DOWN, 3); /* Measure */
    ui_port_narrow_assert_inside("measure_idle", true);
    ui_port_narrow_assert_row("measure_idle", 1, X, "Pull", "None", false, false);
    ui_port_narrow_assert_row("measure_idle", 3, X, "Measure", "50 kHz max", true, false);
    measure(1000, 25);
    TEST_ASSERT_TRUE(ui_port_log_contains("gpioapp: pin 39 measure 1.000 kHz duty 25.0 %"));
    ui_port_narrow_assert_inside("measure_1khz", true);
    /* "1.000 kHz duty 25.0 %" after "Measure" is 29 cells: the short form keeps both numbers */
    ui_port_narrow_assert_row("measure_1khz", 3, X, "Measure", "1.000kHz 25.0%", true, false);
    measure(40000, 50);
    ui_port_narrow_assert_row("measure_40khz", 3, X, "Measure", "40.000kHz 50.0%", true, false);
    measure(80000, 50);
    TEST_ASSERT_TRUE(ui_port_log_contains("gpioapp: pin 39 measure > 50 kHz, not measured"));
    ui_port_narrow_assert_inside("measure_too_fast", true);
    ui_port_narrow_assert_row("measure_too_fast", 3, X, "Measure", "> 50 kHz", true, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_pin_list);
    RUN_TEST(test_the_measure_row_keeps_frequency_and_duty);
    return UNITY_END();
}
