/*
 * test_ui_narrow_settings.c — the Settings app on a 240x240 panel (TASKS.md AKN-1602), over
 * the real settings core and the fake NVS of test_ui_settings.c: every value in the
 * right-aligned column, whole, with its label.
 */
#include <stdio.h>
#include "fake_nvs.h"
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_settings.h"
#include "akn_storage.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_settings;
static const akn_app_t *const k_apps[] = {&app_settings};

#define X AKN_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

static void test_the_values_and_their_labels(void)
{
    hal_host_set_now_us(0);
    fake_nvs_reset();
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_settings_init());
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("settings"));
    akn_ui_tick();
    ui_port_narrow_assert_inside("settings", true);
    ui_port_narrow_assert_row("settings", 0, X, "Brightness", "100%", true, false);
    ui_port_narrow_assert_row("settings", 1, X, "Volume", "High", false, false);
    ui_port_narrow_assert_row("settings", 2, X, "Key repeat", "Normal", false, false);
    ui_port_narrow_assert_row("settings", 3, X, "Log level", "Info", false, false);
    ui_port_narrow_assert_row("settings", 4, X, "Screen off", "2 min", false, false);
    ui_port_narrow_assert_row("settings", 5, X, "Restore defaults", NULL, false, false);
    ui_port_narrow_assert_row_in("settings", 6, X, "Storage", "internal 48/64 MB",
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    ui_port_narrow_assert_row_in("settings", 7, X, "Log ring", NULL, AKN_THEME_DISABLED,
                                 AKN_THEME_BG, false);
    ui_port_narrow_assert_row("settings", 8, X, "Factory reset", NULL, false, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_values_and_their_labels);
    return UNITY_END();
}
