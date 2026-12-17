/*
 * test_ui_narrow_diagnostics.c — the Diagnostics screen on a 240x240 panel (TASKS.md
 * AKN-1602), on the fakes of test_ui_diagnostics.c. Its rows are mono10 (37 cells): every row
 * is drawn whole, and an Events row with large counts drops the label's padding, not a digit.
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

static void test_every_row_whole_and_large_counts_kept(void)
{
    akn_diag_snapshot_t snap = {
        .heap_free = 314312,
        .heap_min = 300000,
        .heap_largest = 250000,
        .fps_x10 = 305,
        .ui = {.frames = 1234, .overruns = 2, .render_errors = 0, .join_timeouts = 1},
        .ev_published = 500,
        .ev_dropped = 0,
        .ev_max_depth = 3,
        .uptime_s = 42,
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
    row(0, "Heap free   314312 B", AKN_THEME_ACTIVE);
    row(3, "FPS         30.5", AKN_THEME_ACTIVE);
    row(8, "Events      500 pub 0 drop 3 peak", AKN_THEME_FG);
    row(11, "Task         stack free (B)", AKN_THEME_FG);
    row(12, "akn_ui       3000", AKN_THEME_FG);

    /* counts a long uptime reaches: the padded row would be 41 cells, the unpadded one fits */
    snap.ev_published = 4000000000u;
    snap.ev_dropped = 12;
    snap.ev_max_depth = 32;
    ui_port_diag_set(&snap, tasks, 2);
    sample();
    ui_port_narrow_assert_inside("diagnostics_large", true);
    row(8, "Events 4000000000 pub 12 drop 32 peak", AKN_THEME_FG);

    /* a flood of drops: the label goes too, every digit stays */
    snap.ev_dropped = 1000000u;
    ui_port_diag_set(&snap, tasks, 2);
    sample();
    ui_port_narrow_assert_inside("diagnostics_drops", true);
    row(8, "4000000000 pub 1000000 drop 32 peak", AKN_THEME_FG);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_row_whole_and_large_counts_kept);
    return UNITY_END();
}
