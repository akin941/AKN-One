/*
 * test_ui_narrow_webui.c — the Web: UI app on the 240x240 kit panel
 * (TASKS.md AKN-0037, ADR-0085): pixel-checked warning, running screen with
 * the big unmasked password and status lines, and the safe unavailable
 * message; every screen drawn whole inside the panel.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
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
#include "ui_port_webui.h"
#include "unity.h"

extern const akn_app_t app_webui;
static const akn_app_t *const k_apps[] = {&app_webui};
static bool s_inited;

#define X AKN_THEME_TEXT_X
#define M10 (&gfx_font_mono10)
#define M16 (&gfx_font_mono16)

void setUp(void) {}

void tearDown(void)
{
    (void)akn_ui_pop_to_root();
    akn_ui_tick();
}

static void frame(void)
{
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    frame();
}

static void begin(void)
{
    if (!s_inited) {
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        s_inited = true;
    }
    hal_host_set_now_us(0);
    ui_port_webui_reset();
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("webui"));
    frame();
}

static void test_narrow_warning_screen(void)
{
    begin();
    ui_port_narrow_assert_inside("warning", true);
    ui_port_narrow_assert_text("warning", M10, X, 20, "WEB UI", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("warning", M10, X, 32, "authorised lab only", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("warning", M10, X, 44, "Web UI owns the Wi-Fi radio", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("warning", M10, X, 56, "while open; other Wi-Fi off", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("warning", M10, X, 68, "local network only", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("warning", M10, X, 88, "OK: start", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("warning", M10, X, 100, "BACK: exit", AKN_THEME_FG, AKN_THEME_BG);
}

static void test_narrow_running_screen_password_unmasked(void)
{
    begin();
    ui_port_webui_set_credentials("AKN-ONE", "QW34ER56");
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", M10, X, 20, "AP up: AKN-ONE", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 32, "password", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M16, X, 44, "QW34ER56", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 66, "http://192.168.4.1", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 80, "clients 0", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 94, "last none", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 108, "BACK stops", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 216, "single radio: AP only", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 228, "local network only", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_webui_set_station_count(3u);
    ui_port_webui_set_request(200u, 12u);
    const akn_event_t e = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&e));
    frame();
    ui_port_narrow_assert_text("running", M10, X, 80, "clients 3", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 94, "last 200 12s", AKN_THEME_FG, AKN_THEME_BG);
}

static void test_narrow_unavailable_screen(void)
{
    begin();
    ui_port_webui_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("unavailable", true);
    ui_port_narrow_assert_text("unavailable", M10, X, 20, "Web UI unavailable", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("unavailable", M10, X, 32, "Wi-Fi radio not available", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("unavailable", M10, X, 44, "emulator/no radio: safe", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("unavailable", M10, X, 56, "BACK exits", AKN_THEME_FG,
                               AKN_THEME_BG);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_narrow_warning_screen);
    RUN_TEST(test_narrow_running_screen_password_unmasked);
    RUN_TEST(test_narrow_unavailable_screen);
    return UNITY_END();
}
