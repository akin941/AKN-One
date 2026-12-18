/*
 * test_ui_webui.c — the real Web: UI app on the host UI test port at the
 * 240x240 panel (TASKS.md AKN-0037, ADR-0085): lab warning, safe unavailable
 * message, running screen with SSID/password (never masked)/address/clients/
 * last request status, tick refresh, BACK stop closing the port, app exit and
 * no password in console logs.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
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
#include "ui_port_webui.h"
#include "unity.h"

extern const akn_app_t app_webui;
static const akn_app_t *const k_apps[] = {&app_webui};
static bool s_inited;

#define X AKN_THEME_TEXT_X
#define M10 (&gfx_font_mono10)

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

static void publish_tick(void)
{
    const akn_event_t e = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&e));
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

static void assert_warning(void)
{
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

static void assert_no_secret_in_log(void)
{
    static const char *const bad[] = {"LAB23456", "ZY89WXYZ", "password=", "aknweb=", "akncsrf="};
    for (size_t i = 0u; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        for (size_t k = 0u; k < sizeof bad / sizeof bad[0]; k++) {
            TEST_ASSERT_NULL_MESSAGE(strstr(line, bad[k]), line);
        }
    }
}

static void test_warning_exit_without_open(void)
{
    begin();
    assert_warning();
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_webui_opens());
    TEST_ASSERT_FALSE(ui_port_webui_is_open());
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop webui"));
    TEST_ASSERT_TRUE(ui_port_log_contains("webui: closed"));
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_webui_closes());
    assert_no_secret_in_log();
}

static void test_start_running_password_visible_and_refresh(void)
{
    begin();
    ui_port_webui_set_credentials("AKN-ONE", "ZY89WXYZ");
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_webui_opens());
    TEST_ASSERT_TRUE(ui_port_webui_is_open());
    TEST_ASSERT_TRUE(ui_port_webui_tick_running());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_webui_wifi_stops()); /* survey yields */
    TEST_ASSERT_TRUE(ui_port_log_contains("webui: started ssid=AKN-ONE"));

    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", M10, X, 20, "AP up: AKN-ONE", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 32, "password", AKN_THEME_ACCENT, AKN_THEME_BG);
    /* The password is shown in large text, not masked. */
    ui_port_narrow_assert_text("running", &gfx_font_mono16, X, 44, "ZY89WXYZ", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 66, "http://192.168.4.1", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 80, "clients 0", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 94, "last none", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 108, "BACK stops", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 216, "single radio: AP only", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 228, "local network only", AKN_THEME_FG,
                               AKN_THEME_BG);

    /* Tick refreshes clients and last request status/age. */
    ui_port_webui_set_station_count(2u);
    ui_port_webui_set_request(200u, 3u);
    publish_tick();
    ui_port_narrow_assert_text("running", M10, X, 80, "clients 2", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", M10, X, 94, "last 200 3s", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_webui_set_request(401u, 0u);
    publish_tick();
    ui_port_narrow_assert_text("running", M10, X, 94, "last 401 0s", AKN_THEME_FG, AKN_THEME_BG);
    assert_no_secret_in_log();
}

static void test_back_stops_server_then_exits(void)
{
    begin();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_webui_is_open());
    press(AKN_KEY_BACK); /* stop server, back to warning */
    TEST_ASSERT_FALSE(ui_port_webui_is_open());
    TEST_ASSERT_FALSE(ui_port_webui_tick_running());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_webui_closes());
    TEST_ASSERT_TRUE(ui_port_log_contains("webui: stopped reason=user"));
    assert_warning();
    press(AKN_KEY_BACK); /* leave the app */
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop webui"));
    TEST_ASSERT_TRUE(ui_port_log_contains("webui: closed"));
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_webui_closes());
    assert_no_secret_in_log();
}

static void test_open_failure_shows_safe_message(void)
{
    begin();
    ui_port_webui_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_webui_opens());
    TEST_ASSERT_FALSE(ui_port_webui_is_open());
    TEST_ASSERT_FALSE(ui_port_webui_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("webui: open failed: I/O error"));
    ui_port_narrow_assert_inside("unavailable", true);
    ui_port_narrow_assert_text("unavailable", M10, X, 20, "Web UI unavailable", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("unavailable", M10, X, 32, "Wi-Fi radio not available", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("unavailable", M10, X, 44, "emulator/no radio: safe", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("unavailable", M10, X, 56, "BACK exits", AKN_THEME_FG,
                               AKN_THEME_BG);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop webui"));
    assert_no_secret_in_log();
}

static void test_exit_while_running_closes_everything(void)
{
    begin();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_webui_is_open());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_pop_to_root());
    frame();
    TEST_ASSERT_FALSE(ui_port_webui_is_open());
    TEST_ASSERT_FALSE(ui_port_webui_tick_running());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_webui_closes());
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop webui"));
    TEST_ASSERT_TRUE(ui_port_log_contains("webui: closed"));
    assert_no_secret_in_log();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_warning_exit_without_open);
    RUN_TEST(test_start_running_password_visible_and_refresh);
    RUN_TEST(test_back_stops_server_then_exits);
    RUN_TEST(test_open_failure_shows_safe_message);
    RUN_TEST(test_exit_while_running_closes_everything);
    return UNITY_END();
}
