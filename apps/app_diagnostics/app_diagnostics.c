/*
 * app_diagnostics.c — Diagnostics / system monitor (TASKS.md AKN-0109,
 * AKN-0018): akn_diag's snapshot and task table in the 6x10 font, refreshed
 * on every diag sample (AKN_SYS_DIAG_SAMPLE, once a second); only rows whose
 * text changed are redrawn. Page 1 (System) shows CPU load/idle, RAM, PSRAM,
 * flash, uptime, task and log counts, firmware version, FPS and the refresh/
 * limit lines; page 2 (Tasks) shows the task stack high-water table.
 * LEFT/RIGHT switch pages. Each refresh logs the heap and FPS it drew. FPS
 * and overruns are reported, never gated in simulation (ADR-0011).
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "gfx_font.h"
#include "akn_app.h"
#include "akn_diag.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_theme.h"
#include "sysmon_view.h"

#define ROWS      SYSMON_ROWS
#define ROW_PITCH 12 /* 10 px cells + 2 */

/* NOTE: the rows' text (864 B) in PSRAM: only the UI task formats and draws it, and the internal
 * floor keeps room for the USB staging volume (ADR-0042 §5). */
static EXT_RAM_BSS_ATTR char s_rows[ROWS][SYSMON_ROW_CHARS];
static akn_screen_t s_screen;
static sysmon_page_t s_page;
static int s_cols;

static int16_t row_y(int i)
{
    return (int16_t)(akn_ui_content_rect().y + 4 + i * ROW_PITCH);
}

static uint16_t row_fg(int i)
{
    if (i == 0) {
        return AKN_THEME_ACTIVE; /* CPU load */
    }
    if (s_page == SYSMON_PAGE_SYSTEM && i == 11) {
        return AKN_THEME_ACTIVE; /* FPS */
    }
    return AKN_THEME_FG;
}

/* Fills `rows` from the current snapshot and task table. */
static void format_rows(char rows[ROWS][SYSMON_ROW_CHARS])
{
    akn_diag_snapshot_t d = {0};
    (void)akn_diag_snapshot(&d);
    akn_diag_task_t tasks[SYSMON_TASK_ROWS];
    size_t n = akn_diag_tasks(tasks, SYSMON_TASK_ROWS);
    (void)sysmon_format(&d, tasks, n, s_page, s_cols, rows);
    AKN_LOGI("diagnostics", "heap=%lu fps=%lu.%lu", (unsigned long)d.heap_free,
             (unsigned long)(d.fps_x10 / 10), (unsigned long)(d.fps_x10 % 10));
}

static bool diag_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type == AKN_EVT_KEY) {
        akn_key_t key = (akn_key_t)e->key.key;
        if (key == AKN_KEY_BACK) {
            return false; /* akn_ui pops the app */
        }
        if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) &&
            e->key.action == AKN_KEY_SHORT) {
            s_page = s_page == SYSMON_PAGE_SYSTEM ? SYSMON_PAGE_TASKS : SYSMON_PAGE_SYSTEM;
            char next[ROWS][SYSMON_ROW_CHARS];
            format_rows(next);
            memcpy(s_rows, next, sizeof s_rows);
            akn_ui_invalidate(self, akn_ui_content_rect());
            AKN_LOGI("diagnostics", "page=%s", sysmon_page_label(s_page));
            return true;
        }
        return true;
    }
    if (e->type != AKN_EVT_SYSTEM || e->system.id != AKN_SYS_DIAG_SAMPLE) {
        return false;
    }
    char next[ROWS][SYSMON_ROW_CHARS];
    format_rows(next);
    int16_t w = akn_ui_content_rect().w;
    for (int i = 0; i < ROWS; i++) {
        if (strcmp(next[i], s_rows[i]) != 0) {
            memcpy(s_rows[i], next[i], SYSMON_ROW_CHARS);
            akn_ui_invalidate(self, (gfx_rect_t){0, row_y(i), w, ROW_PITCH});
        }
    }
    return true;
}

static void diag_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_fill(s, s->clip, AKN_THEME_BG);
    for (int i = 0; i < ROWS; i++) {
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, row_y(i), s_rows[i], row_fg(i),
                       AKN_THEME_BG, true);
    }
}

static akn_screen_t *diag_screen(void *state)
{
    (void)state;
    s_page = SYSMON_PAGE_SYSTEM;
    s_cols = akn_ui_text_cols(gfx_font_mono10.w, false);
    format_rows(s_rows);
    s_screen =
        (akn_screen_t){.name = "Diagnostics", .on_event = diag_event, .on_render = diag_render};
    return &s_screen;
}

/* Launcher icon (16x16, 1bpp — ui_menu.h): a pulse trace. */
static const uint8_t k_icon[32] = {
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x40, 0x00, 0x40, 0x00, 0xA0, 0x00, 0xA0, 0x01, 0x10,
    0xF1, 0x1F, 0x0A, 0x08, 0x0A, 0x08, 0x04, 0x04, 0x04, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const akn_app_t app_diagnostics = {
    .id = "diagnostics",
    .title = "Diagnostics",
    .category = "System",
    .screen = diag_screen,
    .icon = k_icon,
};
