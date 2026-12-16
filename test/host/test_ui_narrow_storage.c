/*
 * test_ui_narrow_storage.c — the Storage app on a 240x240 panel (TASKS.md STARK-1602), on the
 * fakes of test_ui_storage.c: a small card's status as on 320x240, a 32 GB card's figures
 * without the "Mounted, " that no longer fits, and the eject dialog.
 */
#include <stdio.h>
#include <string.h>
#include "stark_app.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_hal_host_control.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "storage_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const stark_app_t app_storage;
static const stark_app_t *const k_apps[] = {&app_storage};

#define X STARK_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

static void frame(void)
{
    stark_ui_tick();
}

static void test_the_status_row_keeps_the_figures(void)
{
    hal_host_set_now_us(0);
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(STARK_OK, stark_event_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_display_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_ui_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_init(k_apps, 1));
    TEST_ASSERT_EQUAL(STARK_OK, storage_ui_init());
    ui_port_storage_set(STARK_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    frame();
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_launch("storage"));
    frame();
    ui_port_narrow_assert_inside("mounted_64", true);
    ui_port_narrow_assert_row_in("mounted_64", 0, X, "Mounted, 48 of 64 MB free", NULL,
                                 STARK_THEME_DISABLED, STARK_THEME_BG, false);
    ui_port_narrow_assert_row("mounted_64", 1, X, "Eject", NULL, true, false);
    ui_port_narrow_assert_row("mounted_64", 3, X, "Write test (100 kB)", NULL, false, false);

    ui_port_storage_set(STARK_STORAGE_MOUNTED, 32768ull << 20, 31744ull << 20);
    frame();
    ui_port_narrow_assert_inside("mounted_32g", true);
    ui_port_narrow_assert_row_in("mounted_32g", 0, X, "31744 of 32768 MB free", NULL,
                                 STARK_THEME_DISABLED, STARK_THEME_BG, false);

    ui_port_reset_records();
    ui_port_short(STARK_KEY_OK); /* Eject */
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Eject card?\""));
    ui_port_narrow_assert_inside("eject_confirm", true);
    ui_port_short(STARK_KEY_BACK);
    frame();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_status_row_keeps_the_figures);
    return UNITY_END();
}
