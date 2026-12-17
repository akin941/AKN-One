/*
 * app_inputtest.c — Input Test (TASKS.md AKN-0020): each key's state, its
 * last action and a press counter, live. Only the changed key's row is
 * redrawn. BACK still exits (after its row shows the press).
 */
#include <stdio.h>
#include "gfx_font.h"
#include "akn_app.h"
#include "akn_input.h"
#include "akn_theme.h"

#define ROW_Y(k) (int16_t)(akn_ui_content_rect().y + 8 + (k) * 28)
#define ROW_H    28

static const char *const k_names[AKN_KEY_COUNT] = {"UP", "DOWN", "LEFT", "RIGHT", "OK", "BACK"};
static const char *const k_actions[] = {"press", "release", "repeat", "long", "short", "chord"};
_Static_assert(sizeof k_actions / sizeof k_actions[0] == AKN_KEY_CHORD + 1,
               "one name per akn_key_action_t");

static bool s_down[AKN_KEY_COUNT];
static int s_last[AKN_KEY_COUNT]; /* akn_key_action_t, or -1 */
static unsigned s_presses[AKN_KEY_COUNT];
static akn_screen_t s_screen;

static bool input_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type != AKN_EVT_KEY || e->key.key >= AKN_KEY_COUNT) {
        return false;
    }
    int k = e->key.key;
    s_last[k] = e->key.action;
    if (e->key.action == AKN_KEY_PRESS) {
        s_down[k] = true;
        s_presses[k]++;
    } else if (e->key.action == AKN_KEY_RELEASE) {
        s_down[k] = false;
    }
    akn_ui_invalidate(self, (gfx_rect_t){0, ROW_Y(k), akn_ui_content_rect().w, ROW_H});
    /* BACK short is left unconsumed so akn_ui still pops the app. */
    return !(k == AKN_KEY_BACK && e->key.action == AKN_KEY_SHORT);
}

static void input_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_fill(s, s->clip, AKN_THEME_BG);
    for (int k = 0; k < AKN_KEY_COUNT; k++) {
        char line[48];
        (void)snprintf(line, sizeof line, "%-6s %-4s %-8s n=%u", k_names[k],
                       s_down[k] ? "DOWN" : "up", s_last[k] >= 0 ? k_actions[s_last[k]] : "-",
                       s_presses[k]);
        uint16_t fg = s_down[k] ? AKN_THEME_ACTIVE : AKN_THEME_FG;
        (void)gfx_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, (int16_t)(ROW_Y(k) + 6), line, fg,
                       AKN_THEME_BG, true);
    }
}

static akn_err_t input_start(void **state)
{
    (void)state;
    for (int k = 0; k < AKN_KEY_COUNT; k++) {
        s_down[k] = false;
        s_last[k] = -1;
        s_presses[k] = 0;
    }
    return AKN_OK;
}

static akn_screen_t *input_screen(void *state)
{
    (void)state;
    s_screen =
        (akn_screen_t){.name = "Input Test", .on_event = input_event, .on_render = input_render};
    return &s_screen;
}

/* Launcher icon (16x16, 1bpp — ui_menu.h). */
static const uint8_t k_icon[32] = {
    0x00, 0x00, 0x03, 0xC0, 0x02, 0x40, 0x02, 0x40, 0x02, 0x40, 0x7E, 0x7E, 0x40, 0x02, 0x40, 0x02,
    0x7E, 0x7E, 0x02, 0x40, 0x02, 0x40, 0x02, 0x40, 0x03, 0xC0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
};

const akn_app_t app_inputtest = {
    .id = "inputtest",
    .title = "Input Test",
    .category = "Developer",
    .on_start = input_start,
    .screen = input_screen,
    .icon = k_icon,
};
