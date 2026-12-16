/*
 * test_ui_narrow_settings.c — the Settings app on a 240x240 panel (TASKS.md STARK-1602), over
 * the real settings core and the fake NVS of test_ui_settings.c: every value in the
 * right-aligned column, whole, with its label.
 */
#include <stdio.h>
#include "fake_nvs.h"
#include "stark_app.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_hal_host_control.h"
#include "stark_settings.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const stark_app_t app_settings;
static const stark_app_t *const k_apps[] = {&app_settings};

#define X STARK_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

static void test_the_values_and_their_labels(void)
{
    hal_host_set_now_us(0);
    fake_nvs_reset();
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(STARK_OK, stark_event_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_display_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_ui_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_settings_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_init(k_apps, 1));
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_launch("settings"));
    stark_ui_tick();
    ui_port_narrow_assert_inside("settings", true);
    ui_port_narrow_assert_row("settings", 0, X, "Brightness", "100%", true, false);
    ui_port_narrow_assert_row("settings", 1, X, "Volume", "High", false, false);
    ui_port_narrow_assert_row("settings", 2, X, "Key repeat", "Normal", false, false);
    ui_port_narrow_assert_row("settings", 3, X, "Log level", "Info", false, false);
    ui_port_narrow_assert_row("settings", 4, X, "Screen off", "2 min", false, false);
    ui_port_narrow_assert_row("settings", 5, X, "Restore defaults", NULL, false, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_values_and_their_labels);
    return UNITY_END();
}
