/*
 * test_sysmon_view.c — the system monitor's pure view model (TASKS.md
 * AKN-0018): System and Tasks page rows, units, narrow-column shortening.
 */
#include <stdio.h>
#include <string.h>
#include "sysmon_view.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static akn_diag_snapshot_t sample_snapshot(void)
{
    akn_diag_snapshot_t s = {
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
    };
    (void)snprintf(s.version, sizeof s.version, "v1.0-test");
    return s;
}

static void test_system_page_rows(void)
{
    akn_diag_snapshot_t s = sample_snapshot();
    char rows[SYSMON_ROWS][SYSMON_ROW_CHARS];
    TEST_ASSERT_EQUAL_size_t(SYSMON_ROWS, sysmon_format(&s, NULL, 0, SYSMON_PAGE_SYSTEM, 50, rows));
    TEST_ASSERT_EQUAL_STRING("CPU load  45% idle 55%", rows[0]);
    TEST_ASSERT_EQUAL_STRING("RAM 13/320 kB used", rows[1]); /* (327680-314312)/1024 = 13 */
    TEST_ASSERT_EQUAL_STRING("Heap free   314312 B", rows[2]);
    TEST_ASSERT_EQUAL_STRING("Heap min    300000 B", rows[3]);
    TEST_ASSERT_EQUAL_STRING("Heap largest 250000 B", rows[4]);
    TEST_ASSERT_EQUAL_STRING("PSRAM free 8000/8192 kB", rows[5]);
    TEST_ASSERT_EQUAL_STRING("Flash 16MB app 1500/4096kB", rows[6]);
    TEST_ASSERT_EQUAL_STRING("Uptime     00:00:42", rows[7]);
    TEST_ASSERT_EQUAL_STRING("Tasks 14  Logs 12 lines", rows[8]);
    TEST_ASSERT_EQUAL_STRING("Log ring 1234/4096 B", rows[9]);
    TEST_ASSERT_EQUAL_STRING("Firmware v1.0-test", rows[10]);
    TEST_ASSERT_EQUAL_STRING("FPS 30.5  Overruns 2", rows[11]);
    TEST_ASSERT_EQUAL_STRING("Events 500 pub 3 drop", rows[12]);
    TEST_ASSERT_EQUAL_STRING("Frames 1234  Render err 1", rows[13]);
    TEST_ASSERT_EQUAL_STRING("Join t/o 1  Peak depth 4", rows[14]);
    TEST_ASSERT_EQUAL_STRING("Limits: 1 s sample, log ring", rows[15]);
    TEST_ASSERT_EQUAL_STRING("Refresh 1 s  L/R page 1/2", rows[16]);
    TEST_ASSERT_EQUAL_STRING("CPU 1 s window, ring cap 4096 B", rows[17]);
}

static void test_narrow_columns_and_long_events(void)
{
    akn_diag_snapshot_t s = sample_snapshot();
    s.ev_published = 4000000000u;
    s.ev_dropped = 1000000u;
    char rows[SYSMON_ROWS][SYSMON_ROW_CHARS];
    (void)sysmon_format(&s, NULL, 0, SYSMON_PAGE_SYSTEM, 37, rows);
    for (int i = 0; i < SYSMON_ROWS; i++) {
        TEST_ASSERT_TRUE(strlen(rows[i]) <= 37u);
    }
    TEST_ASSERT_EQUAL_STRING("Events 4000000000 pub 1000000 drop", rows[12]);
    s.ev_dropped = UINT32_MAX;
    s.ev_published = UINT32_MAX;
    (void)sysmon_format(&s, NULL, 0, SYSMON_PAGE_SYSTEM, 30, rows);
    TEST_ASSERT_TRUE(strlen(rows[12]) <= 30u);
    TEST_ASSERT_NOT_NULL(strstr(rows[12], "pub"));
}

static void test_tasks_page_and_labels(void)
{
    akn_diag_snapshot_t s = sample_snapshot();
    const akn_diag_task_t tasks[] = {{"akn_ui", 3000}, {"IDLE0", 900}};
    char rows[SYSMON_ROWS][SYSMON_ROW_CHARS];
    (void)sysmon_format(&s, tasks, 2, SYSMON_PAGE_TASKS, 37, rows);
    TEST_ASSERT_EQUAL_STRING("Tasks 14  stack free (B)", rows[0]);
    TEST_ASSERT_EQUAL_STRING("akn_ui       3000", rows[1]);
    TEST_ASSERT_EQUAL_STRING("IDLE0        900", rows[2]);
    TEST_ASSERT_EQUAL_STRING("", rows[3]);
    TEST_ASSERT_EQUAL_STRING("Refresh 1 s  L/R page 2/2", rows[16]);
    TEST_ASSERT_EQUAL_STRING("Stack high-water (min free B)", rows[17]);
    TEST_ASSERT_EQUAL_STRING("system", sysmon_page_label(SYSMON_PAGE_SYSTEM));
    TEST_ASSERT_EQUAL_STRING("tasks", sysmon_page_label(SYSMON_PAGE_TASKS));
    (void)sysmon_format(NULL, NULL, 0, SYSMON_PAGE_SYSTEM, 37, rows);
    TEST_ASSERT_EQUAL_STRING("", rows[0]);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_system_page_rows);
    RUN_TEST(test_narrow_columns_and_long_events);
    RUN_TEST(test_tasks_page_and_labels);
    return UNITY_END();
}
