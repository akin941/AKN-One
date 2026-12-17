/*
 * test_ui_narrow_storage.c — the Storage app on a 240x240 panel (TASKS.md AKN-1602), on the
 * fakes of test_ui_storage.c: a small card's status as on 320x240, a 32 GB card's figures
 * without the "Mounted, " that no longer fits, and the eject dialog.
 */
#include <stdio.h>
#include <string.h>
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "storage_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_storage;
static const akn_app_t *const k_apps[] = {&app_storage};

#define X AKN_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

static void frame(void)
{
    akn_ui_tick();
}

static void test_the_status_row_keeps_the_figures(void)
{
    hal_host_set_now_us(0);
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    TEST_ASSERT_EQUAL(AKN_OK, storage_ui_init());
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    frame();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("storage"));
    frame();
    ui_port_narrow_assert_inside("mounted_64", true);
    ui_port_narrow_assert_row_in("mounted_64", 0, X, "Mounted, 48 of 64 MB free", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    ui_port_narrow_assert_row("mounted_64", 1, X, "Eject", NULL, true, false);
    ui_port_narrow_assert_row("mounted_64", 3, X, "Write test (100 kB)", NULL, false, false);

    ui_port_storage_set(AKN_STORAGE_MOUNTED, 32768ull << 20, 31744ull << 20);
    frame();
    ui_port_narrow_assert_inside("mounted_32g", true);
    ui_port_narrow_assert_row_in("mounted_32g", 0, X, "31744 of 32768 MB free", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);

    ui_port_reset_records();
    ui_port_short(AKN_KEY_OK); /* Eject */
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Eject card?\""));
    ui_port_narrow_assert_inside("eject_confirm", true);
    ui_port_short(AKN_KEY_BACK);
    frame();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_status_row_keeps_the_figures);
    return UNITY_END();
}
