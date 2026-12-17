/*
 * test_ui_diagnostics.c — the real Diagnostics / system monitor screen on
 * the host UI test port (TASKS.md AKN-0109, AKN-0018): the System page
 * (CPU, RAM, PSRAM, flash, uptime, tasks, logs, firmware, FPS, limits),
 * page switching to the task table, and per-row partial redraws on a new
 * 1 s sample.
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
#include "unity.h"

extern const akn_app_t app_diagnostics;
static const akn_app_t *const k_apps[] = {&app_diagnostics};

void setUp(void)
{}
void tearDown(void)
{}

#define ROW_Y(i) (int16_t)(AKN_THEME_STATUSBAR_H + 4 + (i) * 12)

static void assert_row(int i, const char *text, uint16_t fg)
{
    static uint16_t expect[UI_PORT_W * 12];
    for (size_t k = 0; k < sizeof expect / sizeof expect[0]; k++) {
        expect[k] = AKN_THEME_BG;
    }
    gfx_surface_t s;
    gfx_surface_init(&s, expect, UI_PORT_W, 10, 0, ROW_Y(i));
    (void)gfx_text(&s, &gfx_font_mono10, AKN_THEME_TEXT_X, ROW_Y(i), text, fg, AKN_THEME_BG,
                   true);
    for (int y = 0; y < 10; y++) {
        for (int x = 0; x < UI_PORT_W; x++) {
            if (expect[y * UI_PORT_W + x] != ui_port_pixel(x, ROW_Y(i) + y)) {
                char msg[96];
                snprintf(msg, sizeof msg, "row %d (\"%s\") differs at %d,%d", i, text, x,
                         ROW_Y(i) + y);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    }
}

static void sample_event(void)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_DIAG_SAMPLE;
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&e));
}

static void base_snapshot(akn_diag_snapshot_t *snap)
{
    memset(snap, 0, sizeof *snap);
    snap->heap_free = 314312;
    snap->heap_min = 300000;
    snap->heap_largest = 250000;
    snap->fps_x10 = 305;
    snap->ui = (akn_diag_ui_t){.frames = 1234, .overruns = 2, .render_errors = 1,
                               .join_timeouts = 1};
    snap->ev_published = 500;
    snap->ev_max_depth = 4;
    snap->uptime_s = 42;
    snap->cpu_load_pct = 45;
    snap->ram_total = 327680;
    snap->psram_free = 8192000;
    snap->psram_total = 8388608;
    snap->flash_total = 16u * 1024u * 1024u;
    snap->flash_app_used = 1536000;
    snap->flash_app_slot = 4u * 1024u * 1024u;
    snap->task_count = 14;
    snap->log_lines = 12;
    snap->log_bytes = 1234;
    snap->log_cap = 4096;
    (void)snprintf(snap->version, sizeof snap->version, "v1.0-test");
}

static void test_diagnostics_screen(void)
{
    akn_diag_snapshot_t snap;
    base_snapshot(&snap);
    const akn_diag_task_t tasks[] = {{"akn_ui", 3000}, {"IDLE0", 900}};
    ui_port_diag_set(&snap, tasks, 2);

    hal_host_set_now_us(0);
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    akn_ui_tick();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("diagnostics"));
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("diagnostics: heap=314312 fps=30.5"));
    assert_row(0, "CPU load  45% idle 55%", AKN_THEME_ACTIVE);
    assert_row(1, "RAM 13/320 kB used", AKN_THEME_FG);
    assert_row(2, "Heap free   314312 B", AKN_THEME_FG);
    assert_row(5, "PSRAM free 8000/8192 kB", AKN_THEME_FG);
    assert_row(6, "Flash 16MB app 1500/4096kB", AKN_THEME_FG);
    assert_row(7, "Uptime     00:00:42", AKN_THEME_FG);
    assert_row(8, "Tasks 14  Logs 12 lines", AKN_THEME_FG);
    assert_row(10, "Firmware v1.0-test", AKN_THEME_FG);
    assert_row(11, "FPS 30.5  Overruns 2", AKN_THEME_ACTIVE);
    assert_row(16, "Refresh 1 s  L/R page 1/2", AKN_THEME_FG);
    assert_row(17, "CPU 1 s window, ring cap 4096 B", AKN_THEME_FG);
    (void)ui_port_dump_ppm("ui_diagnostics.ppm");

    /* Page 2: the task table. */
    ui_port_short(AKN_KEY_RIGHT);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("diagnostics: page=tasks"));
    assert_row(0, "Tasks 14  stack free (B)", AKN_THEME_ACTIVE);
    assert_row(1, "akn_ui       3000", AKN_THEME_FG);
    assert_row(2, "IDLE0        900", AKN_THEME_FG);
    assert_row(16, "Refresh 1 s  L/R page 2/2", AKN_THEME_FG);
    ui_port_short(AKN_KEY_LEFT);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("diagnostics: page=system"));

    /* A new sample: only the uptime row changed — exactly that row redraws. */
    snap.uptime_s = 43;
    ui_port_diag_set(&snap, tasks, 2);
    ui_port_reset_records();
    sample_event();
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("diagnostics: heap=314312 fps=30.5"));
    TEST_ASSERT_EQUAL_UINT(1, ui_port_render_count());
    TEST_ASSERT_EQUAL_INT16(ROW_Y(7), ui_port_render_area(0).y);
    assert_row(7, "Uptime     00:00:43", AKN_THEME_FG);

    /* An unchanged sample redraws nothing; BACK leaves. */
    ui_port_reset_records();
    sample_event();
    akn_ui_tick();
    TEST_ASSERT_EQUAL_UINT(0, ui_port_render_count());
    ui_port_short(AKN_KEY_BACK);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop diagnostics"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_diagnostics_screen);
    return UNITY_END();
}
