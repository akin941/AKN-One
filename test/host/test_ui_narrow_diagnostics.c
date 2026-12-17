/*
 * test_ui_narrow_diagnostics.c — the Diagnostics / system monitor screen on
 * a 240x240 panel (TASKS.md AKN-1602, AKN-0018), on the fakes of
 * test_ui_diagnostics.c. Every row is mono10 (37 cells) and drawn whole.
 */
#include <stdio.h>
#include <string.h>
#include "gfx_font.h"
#include "akn_app.h"
#include "akn_diag.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_diag.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const akn_app_t app_diagnostics;
static const akn_app_t *const k_apps[] = {&app_diagnostics};

#define X        AKN_THEME_TEXT_X
#define ROW_Y(i) (int16_t)(AKN_THEME_STATUSBAR_H + 4 + (i) * 12)

void setUp(void)
{}
void tearDown(void)
{}

static void row(int i, const char *text, uint16_t fg)
{
    ui_port_narrow_assert_text("diagnostics", &gfx_font_mono10, X, ROW_Y(i), text, fg,
                               AKN_THEME_BG);
}

static void sample(void)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_DIAG_SAMPLE;
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&e));
    akn_ui_tick();
}

static void test_every_row_whole_on_a_240_panel(void)
{
    akn_diag_snapshot_t snap = {
        .heap_free = 314312,
        .heap_min = 300000,
        .heap_largest = 250000,
        .fps_x10 = 305,
        .ui = {.frames = 1234, .overruns = 2, .render_errors = 1, .join_timeouts = 1},
        .ev_published = 500,
        .ev_dropped = 3,
        .ev_max_depth = 4,
        .uptime_s = 42,
        .cpu_load_pct = 45,
        .ram_total = 327680,
        .psram_free = 8192000,
        .psram_total = 8388608,
        .flash_total = 16u * 1024u * 1024u,
        .flash_app_used = 1536000,
        .flash_app_slot = 4u * 1024u * 1024u,
        .task_count = 14,
        .log_lines = 12,
        .log_bytes = 1234,
        .log_cap = 4096,
        .version = "v1.0-test",
    };
    const akn_diag_task_t tasks[] = {{"akn_ui", 3000}, {"IDLE0", 900}};
    ui_port_diag_set(&snap, tasks, 2);
    hal_host_set_now_us(0);
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    akn_ui_tick();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("diagnostics"));
    akn_ui_tick();
    ui_port_narrow_assert_inside("diagnostics", true);
    row(0, "CPU load  45% idle 55%", AKN_THEME_ACTIVE);
    row(1, "RAM 13/320 kB used", AKN_THEME_FG);
    row(6, "Flash 16MB app 1500/4096kB", AKN_THEME_FG);
    row(7, "Uptime     00:00:42", AKN_THEME_FG);
    row(8, "Tasks 14  Logs 12 lines", AKN_THEME_FG);
    row(10, "Firmware v1.0-test", AKN_THEME_FG);
    row(11, "FPS 30.5  Overruns 2", AKN_THEME_ACTIVE);
    row(12, "Events 500 pub 3 drop", AKN_THEME_FG);
    row(16, "Refresh 1 s  L/R page 1/2", AKN_THEME_FG);
    row(17, "CPU 1 s window, ring cap 4096 B", AKN_THEME_FG);

    /* Large counters still fit (or shorten without losing digits). */
    snap.ev_published = 4000000000u;
    snap.ev_dropped = 1000000u;
    ui_port_diag_set(&snap, tasks, 2);
    sample();
    ui_port_narrow_assert_inside("diagnostics_large", true);
    row(12, "Events 4000000000 pub 1000000 drop", AKN_THEME_FG);

    /* Tasks page on the narrow panel. */
    ui_port_short(AKN_KEY_RIGHT);
    akn_ui_tick();
    ui_port_narrow_assert_inside("diagnostics_tasks", true);
    row(0, "Tasks 14  stack free (B)", AKN_THEME_ACTIVE);
    row(1, "akn_ui       3000", AKN_THEME_FG);
    row(2, "IDLE0        900", AKN_THEME_FG);
    row(16, "Refresh 1 s  L/R page 2/2", AKN_THEME_FG);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_row_whole_on_a_240_panel);
    return UNITY_END();
}
