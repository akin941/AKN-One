/*
 * app_diagnostics.c — Diagnostics (TASKS.md AKN-0109): akn_diag's
 * snapshot and task table in the 6x10 font, refreshed on every diag sample
 * (AKN_SYS_DIAG_SAMPLE, once a second); only rows whose text changed are
 * redrawn. Each refresh logs the heap and FPS it drew. FPS and overruns are
 * reported, never gated in simulation (ADR-0011).
 */
#include <stdio.h>
#include <string.h>

#include "esp_attr.h"
#include "gfx_font.h"
#include "akn_app.h"
#include "akn_diag.h"
#include "akn_log.h"
#include "akn_theme.h"

#define ROWS      18
#define ROW_PITCH 12 /* 10 px cells + 2 */
#define ROW_CHARS 48
#define TASK_ROW0 12
#define MAX_TASKS (ROWS - TASK_ROW0)

/* NOTE: the rows' text (864 B) in PSRAM: only the UI task formats and draws it, and the internal
 * floor keeps room for the USB staging volume (ADR-0042 §5). */
static EXT_RAM_BSS_ATTR char s_rows[ROWS][ROW_CHARS];
static akn_screen_t s_screen;

static int16_t row_y(int i)
{
    return (int16_t)(akn_ui_content_rect().y + 4 + i * ROW_PITCH);
}

/* Fills `rows` from the current snapshot and task table. */
static void format_rows(char rows[ROWS][ROW_CHARS])
{
    akn_diag_snapshot_t d = {0};
    (void)akn_diag_snapshot(&d);
    memset(rows, 0, ROWS * ROW_CHARS);
    (void)snprintf(rows[0], ROW_CHARS, "Heap free   %lu B", (unsigned long)d.heap_free);
    (void)snprintf(rows[1], ROW_CHARS, "Heap min    %lu B", (unsigned long)d.heap_min);
    (void)snprintf(rows[2], ROW_CHARS, "Largest     %lu B", (unsigned long)d.heap_largest);
    (void)snprintf(rows[3], ROW_CHARS, "FPS         %lu.%lu", (unsigned long)(d.fps_x10 / 10),
                   (unsigned long)(d.fps_x10 % 10));
    (void)snprintf(rows[4], ROW_CHARS, "Frames      %lu", (unsigned long)d.ui.frames);
    (void)snprintf(rows[5], ROW_CHARS, "Overruns    %lu", (unsigned long)d.ui.overruns);
    (void)snprintf(rows[6], ROW_CHARS, "Render err  %lu", (unsigned long)d.ui.render_errors);
    (void)snprintf(rows[7], ROW_CHARS, "Join t/o    %lu", (unsigned long)d.ui.join_timeouts);
    (void)snprintf(rows[8], ROW_CHARS, "Events      %lu pub %lu drop %lu peak",
                   (unsigned long)d.ev_published, (unsigned long)d.ev_dropped,
                   (unsigned long)d.ev_max_depth);
    const size_t cols = (size_t)akn_ui_text_cols(gfx_font_mono10.w, false);
    if (strlen(rows[8]) > cols) {
        /* NOTE: on a 240-px panel (37 cells) large counts lose the label's padding, then the
         * label itself ("pub", "drop" and "peak" still say what they count), never a digit. */
        (void)snprintf(rows[8], ROW_CHARS, "Events %lu pub %lu drop %lu peak",
                       (unsigned long)d.ev_published, (unsigned long)d.ev_dropped,
                       (unsigned long)d.ev_max_depth);
    }
    if (strlen(rows[8]) > cols) {
        (void)snprintf(rows[8], ROW_CHARS, "%lu pub %lu drop %lu peak",
                       (unsigned long)d.ev_published, (unsigned long)d.ev_dropped,
                       (unsigned long)d.ev_max_depth);
    }
    (void)snprintf(rows[9], ROW_CHARS, "Uptime      %lu s", (unsigned long)d.uptime_s);
    (void)snprintf(rows[11], ROW_CHARS, "Task         stack free (B)");
    akn_diag_task_t tasks[MAX_TASKS];
    size_t n = akn_diag_tasks(tasks, MAX_TASKS);
    for (size_t i = 0; i < n; i++) {
        (void)snprintf(rows[TASK_ROW0 + i], ROW_CHARS, "%-12.12s %lu", tasks[i].name,
                       (unsigned long)tasks[i].stack_free);
    }
    AKN_LOGI("diagnostics", "heap=%lu fps=%lu.%lu", (unsigned long)d.heap_free,
               (unsigned long)(d.fps_x10 / 10), (unsigned long)(d.fps_x10 % 10));
}

static bool diag_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type != AKN_EVT_SYSTEM || e->system.id != AKN_SYS_DIAG_SAMPLE) {
        return false; /* BACK belongs to akn_ui */
    }
    char next[ROWS][ROW_CHARS];
    format_rows(next);
    int16_t w = akn_ui_content_rect().w;
    for (int i = 0; i < ROWS; i++) {
        if (strcmp(next[i], s_rows[i]) != 0) {
            memcpy(s_rows[i], next[i], ROW_CHARS);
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
        uint16_t fg = i == 3 || i == 0 ? AKN_THEME_ACTIVE : AKN_THEME_FG; /* heap, FPS */
        (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, row_y(i), s_rows[i], fg,
                       AKN_THEME_BG, true);
    }
}

static akn_screen_t *diag_screen(void *state)
{
    (void)state;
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
