/*
 * test_ui_narrow_selftest.c — the Self-Test app on a 240x240 panel (TASKS.md AKN-1602), on the
 * fakes of test_ui_selftest.c: the home list (13 rows, so it scrolls nine at a time as on
 * 320x240), the short summary and the walk, whose longer questions wrap instead of running off.
 */
#include <stdio.h>
#include <string.h>
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_input.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_selftest.h"
#include "unity.h"

extern const akn_app_t app_selftest;
static const akn_app_t *const k_apps[] = {&app_selftest};
static bool s_ui_ready;

#define X AKN_THEME_TEXT_X
#define Y AKN_THEME_STATUSBAR_H

static void text(const char *s, int y, const char *t, uint16_t fg)
{
    ui_port_narrow_assert_text(s, &gfx_font_mono16, X, (int16_t)y, t, fg, AKN_THEME_BG);
}

static akn_err_t fake_export(char *name, size_t cap, size_t *bytes)
{
    (void)snprintf(name, cap, "report_0001.txt");
    *bytes = 1432;
    return AKN_OK;
}

void setUp(void)
{
    hal_host_set_now_us(0);
    ui_port_worker_inline(true);
    ui_port_selftest_reset();
    TEST_ASSERT_EQUAL(AKN_OK, ui_port_selftest_register(10));
    akn_selftest_set_export(fake_export);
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
    ui_port_worker_inline(false);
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
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("selftest"));
    akn_ui_tick();
}

static void test_home_scrolls_nine_rows_at_a_time(void)
{
    start();
    ui_port_narrow_assert_inside("home", true);
    ui_port_narrow_assert_scrollbar("home");
    ui_port_narrow_assert_row("home", 0, X, "Run all", NULL, true, true);
    /* "0 pass  0 attested  0 fail  10 not run" is 38 cells: the short summary keeps the counts */
    ui_port_narrow_assert_row_in("home", 1, X, "0 pass 0 att 0 fail 10 left", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, true);
    ui_port_narrow_assert_row("home", 8, X, "Buttons", "-", false, true);
    presses(AKN_KEY_DOWN, 7); /* the summary row is skipped: Buttons, the last visible row */
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=8 \"Buttons\""));
    ui_port_narrow_assert_row("home", 8, X, "Buttons", "-", true, true);
    press(AKN_KEY_DOWN); /* the next move scrolls the window by one, as on 320x240 */
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=9 \"Display\""));
    ui_port_narrow_assert_inside("home_scrolled", true);
    ui_port_narrow_assert_row_in("home_scrolled", 0, X, "0 pass 0 att 0 fail 10 left", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, true);
    ui_port_narrow_assert_row("home_scrolled", 8, X, "Display", "-", true, true);
    ui_port_narrow_assert_scrollbar("home_scrolled");
    presses(AKN_KEY_UP, 8); /* the app keeps its selection for the next launch */
}

static void test_the_walk_and_the_summary(void)
{
    start();
    press(AKN_KEY_OK); /* Run all */
    akn_ui_tick();     /* the worker's note opens the walk */
    TEST_ASSERT_TRUE(ui_port_log_contains("selftestapp: walk start"));
    ui_port_narrow_assert_inside("walk_buttons", true);
    text("walk_buttons", Y + 4, "Buttons", AKN_THEME_ACCENT);
    text("walk_buttons", Y + 28, "Press each key once", AKN_THEME_FG);
    text("walk_buttons", Y + 80 + 5 * 20, "BACK   ...", AKN_THEME_DISABLED);
    presses(AKN_KEY_UP, 1);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_LEFT);
    press(AKN_KEY_RIGHT);
    press(AKN_KEY_OK);
    press(AKN_KEY_BACK);
    ui_port_narrow_assert_inside("walk_display", false); /* colour bars: magenta is drawn */
    /* "Colour bars and grey ramp: right?" is 33 cells: it wraps, the keys move down a line */
    text("walk_display", Y + 128 + 4, "Display", AKN_THEME_ACCENT);
    text("walk_display", Y + 128 + 28, "Colour bars and grey ramp:", AKN_THEME_FG);
    text("walk_display", Y + 128 + 44, "right?", AKN_THEME_FG);
    text("walk_display", Y + 128 + 16 + 56, "OK yes    BACK no", AKN_THEME_ACTIVE);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("walk_buzzer", true);
    text("walk_buzzer", Y + 28, "Three rising tones: heard?", AKN_THEME_FG);
    text("walk_buzzer", Y + 56, "OK heard  BACK not  UP again", AKN_THEME_ACTIVE);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("walk_led", true);
    text("walk_led", Y + 4, "Status LED", AKN_THEME_ACCENT);
    text("walk_led", Y + 28, "Does the LED blink once a", AKN_THEME_FG);
    text("walk_led", Y + 44, "second?", AKN_THEME_FG);
    text("walk_led", Y + 16 + 56, "OK yes    BACK no", AKN_THEME_ACTIVE);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("selftest: summary 6 pass  3 attested  0 fail  1 skip"));
    ui_port_narrow_assert_inside("summary", true);
    ui_port_narrow_assert_row_in("summary", 1, X, "6 pass 3 att 0 fail 1 skip", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, true);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_home_scrolls_nine_rows_at_a_time);
    RUN_TEST(test_the_walk_and_the_summary);
    return UNITY_END();
}
