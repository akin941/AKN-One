/*
 * test_ui_narrow_uart.c — the UART app on a 240x240 panel (TASKS.md AKN-1602), on the fakes of
 * test_ui_uart.c: home and the monitor. On 37 mono10 cells a hex row holds 12 bytes and an ASCII
 * row 37 characters, so no row runs off the panel; the head lines are drawn whole.
 */
#include <stdio.h>
#include <string.h>
#include "fake_lab.h"
#include "fake_lab_uart_vectors.h"
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_input.h"
#include "akn_lab.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "storage_fake.h"
#include "uartapp.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_uart.h"
#include "unity.h"

extern const akn_app_t app_uart;
static const akn_app_t *const k_apps[] = {&app_uart};
static bool s_ui_ready;

#define X AKN_THEME_TEXT_X

void setUp(void)
{
    hal_host_set_now_us(0);
    ui_port_uart_reset();
    sfake_reset();
    ui_port_worker_inline(true);
    ui_port_worker_stop_after(0);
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

static void start(void)
{
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("uart"));
    akn_ui_tick();
}

static void test_home(void)
{
    start();
    ui_port_narrow_assert_inside("home", true);
    ui_port_narrow_assert_row("home", 0, X, "Monitor", NULL, true, false);
    ui_port_narrow_assert_row("home", 4, X, "Log", "off", false, false);
}

/* The monitor's data rows as mon_render() lays them out: each one whole, in mono10, on the
 * panel; the stats line whole in mono16. */
static void assert_monitor(const char *s, bool hex)
{
    const int16_t y0 = AKN_THEME_STATUSBAR_H;
    akn_lab_uart_stats_t st;
    akn_lab_uart_stats(&st);
    char line[64];
    uartview_stats_text(&st, line, sizeof line);
    ui_port_narrow_assert_text(s, &gfx_font_mono16, X, (int16_t)(y0 + 16), line, AKN_THEME_FG,
                               AKN_THEME_BG);
    size_t first = 0;
    size_t shown = uartview_window(hex, st.buffered, 0, UARTAPP_VISIBLE, &first);
    TEST_ASSERT_EQUAL_UINT(UARTAPP_VISIBLE, shown);
    for (size_t i = 0; i < shown; i++) {
        size_t skip = 0;
        size_t len = 0;
        uint8_t bytes[48];
        char text[64];
        uartview_row_span(hex, st.buffered, first + i, &skip, &len);
        TEST_ASSERT_EQUAL_UINT(hex ? 12u : 37u, len);
        len = akn_lab_uart_ring_read(skip, bytes, len);
        uartview_row_text(hex, bytes, len, text, sizeof text);
        if (y0 + 46 + (int)(i + 1) * 10 > UI_PORT_H) {
            break; /* the 18th row's cell ends 2 px below the panel, as on 320x240: not width */
        }
        ui_port_narrow_assert_text(s, &gfx_font_mono10, X, (int16_t)(y0 + 46 + (int)i * 10), text,
                                   AKN_THEME_FG, AKN_THEME_BG);
    }
}

static void test_the_monitor_rows_fit_the_panel(void)
{
    fake_lab_uart_peer(FAKE_LAB_UART_TEXT, 115200, 0);
    start();
    ui_port_worker_stop_after(40);
    press(AKN_KEY_OK);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("uartapp: monitor 115200 8N1"));
    TEST_ASSERT_EQUAL_UINT(12, uartview_per_row(true));
    TEST_ASSERT_EQUAL_UINT(37, uartview_per_row(false));
    akn_ui_tick();
    ui_port_narrow_assert_inside("monitor_hex", true);
    assert_monitor("monitor_hex", true);
    press(AKN_KEY_OK); /* ASCII */
    ui_port_narrow_assert_inside("monitor_ascii", true);
    assert_monitor("monitor_ascii", false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_home);
    RUN_TEST(test_the_monitor_rows_fit_the_panel);
    return UNITY_END();
}
