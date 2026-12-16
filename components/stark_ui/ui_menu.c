/*
 * ui_menu.c — list menu rendering, key handling and damage (TASKS.md
 * STARK-0018). The arithmetic lives in ui_menu_model.c.
 */
#include "ui_menu.h"
#include "gfx_font.h"
#include "stark_buzzer.h"
#include "stark_display.h"
#include "stark_input.h"
#include "stark_log.h"
#include "stark_theme.h"

static bool item_enabled(size_t index, void *ctx)
{
    const ui_menu_t *m = ctx;
    return !m->items[index].disabled && !m->items[index].header;
}

static bool has_icons(const ui_menu_t *m)
{
    for (size_t i = 0; i < m->count; i++) {
        if (m->items[i].icon != NULL) {
            return true;
        }
    }
    return false;
}

static size_t visible_rows(void)
{
    return (size_t)((stark_display_height() - STARK_THEME_STATUSBAR_H) / STARK_THEME_ROW_H);
}

static bool overflows(const ui_menu_t *m)
{
    return m->count > visible_rows();
}

static gfx_rect_t list_rect(void)
{
    return (gfx_rect_t){0, STARK_THEME_STATUSBAR_H, stark_display_width(),
                        (int16_t)(stark_display_height() - STARK_THEME_STATUSBAR_H)};
}

/* The screen row an item occupies (only valid while it is in the window). */
static gfx_rect_t row_rect(const ui_menu_t *m, size_t index)
{
    size_t row = index - ui_menu_model_top(&m->model);
    int16_t w = (int16_t)(stark_display_width() - (overflows(m) ? STARK_THEME_SCROLLBAR_W : 0));
    return (gfx_rect_t){0, (int16_t)(STARK_THEME_STATUSBAR_H + (int)row * STARK_THEME_ROW_H), w,
                        STARK_THEME_ROW_H};
}

/*
 * Where a label must end so it does not run into its row's value, which starts at *vx
 * (STARK-1602: a 240-px row holds 27 cells). A label that ends at least a cell before the value
 * is not limited (INT16_MAX), so every row that fits draws exactly as before. One that would
 * collide with the value, or touch it, keeps its whole glyphs up to one cell before the value:
 * the value is what the row is for. A value wider than the whole row moves to the label inset
 * (*vx), hiding the label, and loses its end at the panel edge rather than its start.
 */
static int16_t label_limit(int16_t text_x, int16_t label_w, int16_t *vx)
{
    if (*vx < text_x) {
        *vx = text_x;
        return text_x;
    }
    const int16_t cell = gfx_font_mono16.w;
    if (text_x + label_w + cell <= *vx) {
        return INT16_MAX;
    }
    int16_t cells = (int16_t)((*vx - text_x - cell) / cell);
    return (int16_t)(text_x + (cells > 0 ? cells * cell : 0));
}

/* gfx_text() in the menu font, with nothing drawn at or right of x_end. */
static void text_until(gfx_surface_t *s, int16_t x, int16_t y, int16_t x_end, const char *text,
                       uint16_t fg, uint16_t bg)
{
    gfx_rect_t saved = s->clip;
    if (x_end < saved.x + saved.w) {
        s->clip.w = (int16_t)(x_end > saved.x ? x_end - saved.x : 0);
    }
    (void)gfx_text(s, &gfx_font_mono16, x, y, text, fg, bg, true);
    s->clip = saved;
}

static void draw_scrollbar(const ui_menu_t *m, gfx_surface_t *s)
{
    gfx_rect_t list = list_rect();
    gfx_rect_t track = {(int16_t)(list.w - STARK_THEME_SCROLLBAR_W), list.y,
                        STARK_THEME_SCROLLBAR_W, list.h};
    gfx_fill(s, track, STARK_THEME_SCROLL_BAR);
    size_t rows = visible_rows();
    int32_t thumb_h = (int32_t)list.h * (int32_t)rows / (int32_t)m->count;
    int32_t thumb_y = (int32_t)list.h * (int32_t)ui_menu_model_top(&m->model) / (int32_t)m->count;
    gfx_fill(s,
             (gfx_rect_t){track.x, (int16_t)(list.y + thumb_y), STARK_THEME_SCROLLBAR_W,
                          (int16_t)(thumb_h < 4 ? 4 : thumb_h)},
             STARK_THEME_SCROLL_THUMB);
}

static void menu_render(stark_screen_t *self, gfx_surface_t *s)
{
    ui_menu_t *m = self->state;
    gfx_fill(s, list_rect(), STARK_THEME_BG);
    if (m->count == 0) {
        (void)gfx_text(s, &gfx_font_mono16, STARK_THEME_TEXT_X,
                       STARK_THEME_STATUSBAR_H + STARK_THEME_ROW_TEXT_Y, "(empty)",
                       STARK_THEME_DISABLED, STARK_THEME_BG, true);
        return;
    }
    size_t top = ui_menu_model_top(&m->model);
    size_t rows = visible_rows();
    bool icons = has_icons(m);
    for (size_t i = top; i < m->count && i < top + rows; i++) {
        const ui_menu_item_t *it = &m->items[i];
        gfx_rect_t r = row_rect(m, i);
        bool selected =
            ui_menu_model_has_selection(&m->model) && ui_menu_model_selected(&m->model) == i;
        uint16_t bg = selected ? STARK_THEME_SEL_BG : STARK_THEME_BG;
        uint16_t fg = STARK_THEME_FG;
        if (selected) {
            fg = STARK_THEME_SEL_FG;
        } else if (it->header) {
            fg = STARK_THEME_ACCENT;
        } else if (it->disabled) {
            fg = STARK_THEME_DISABLED;
        }
        if (selected) {
            gfx_fill(s, r, bg);
        }
        int16_t text_x = STARK_THEME_TEXT_X;
        if (icons && !it->header) {
            if (it->icon != NULL) {
                gfx_blit_1bpp(s, STARK_THEME_TEXT_X,
                              (int16_t)(r.y + (STARK_THEME_ROW_H - UI_MENU_ICON_SIZE) / 2),
                              it->icon, UI_MENU_ICON_SIZE, UI_MENU_ICON_SIZE, fg, bg, true);
            }
            text_x = STARK_THEME_TEXT_X + UI_MENU_ICON_SIZE + STARK_THEME_ICON_GAP;
        }
        const char *value = m->value != NULL ? m->value(i, m->ctx) : NULL;
        int16_t ty = (int16_t)(r.y + STARK_THEME_ROW_TEXT_Y);
        int16_t label_end = INT16_MAX; /* the surface's clip is the only limit */
        int16_t vx = 0;
        if (value != NULL) {
            vx =
                (int16_t)(r.x + r.w - STARK_THEME_TEXT_X - gfx_text_width(&gfx_font_mono16, value));
            label_end = label_limit(text_x, gfx_text_width(&gfx_font_mono16, it->label), &vx);
        }
        text_until(s, text_x, ty, label_end, it->label, fg, bg);
        if (value != NULL) {
            (void)gfx_text(s, &gfx_font_mono16, vx, ty, value, fg, bg, true);
        }
    }
    if (overflows(m)) {
        draw_scrollbar(m, s);
    }
}

/* After the model moved: repaint the two rows involved, or everything if
 * the window scrolled, and log the new selection. */
static void selection_changed(ui_menu_t *m, size_t old_sel, size_t old_top)
{
    size_t sel = ui_menu_model_selected(&m->model);
    if (ui_menu_model_top(&m->model) != old_top) {
        stark_ui_invalidate(&m->screen, list_rect());
    } else {
        stark_ui_invalidate(&m->screen, row_rect(m, old_sel));
        stark_ui_invalidate(&m->screen, row_rect(m, sel));
    }
    STARK_LOGI("menu", "sel=%u \"%s\"", (unsigned)sel, m->items[sel].label);
    stark_buzzer_click();
}

static bool menu_event(stark_screen_t *self, const stark_event_t *e)
{
    ui_menu_t *m = self->state;
    if (e->type != STARK_EVT_KEY) {
        return false;
    }
    bool press_or_repeat = e->key.action == STARK_KEY_PRESS || e->key.action == STARK_KEY_REPEAT;
    size_t old_sel = ui_menu_model_selected(&m->model);
    size_t old_top = ui_menu_model_top(&m->model);
    bool moved = false;

    switch ((stark_key_t)e->key.key) {
        case STARK_KEY_UP:
        case STARK_KEY_DOWN:
            if (!press_or_repeat) {
                return true;
            }
            moved = ui_menu_model_move(&m->model, e->key.key == STARK_KEY_UP ? -1 : +1);
            break;
        case STARK_KEY_LEFT:
        case STARK_KEY_RIGHT:
            if (!press_or_repeat) {
                return true;
            }
            if (m->adjust != NULL) {
                size_t sel = ui_menu_model_selected(&m->model);
                if (ui_menu_model_has_selection(&m->model) &&
                    m->adjust(sel, e->key.key == STARK_KEY_LEFT ? -1 : +1, m->ctx)) {
                    stark_ui_invalidate(&m->screen, row_rect(m, sel));
                    stark_buzzer_click();
                } else {
                    stark_buzzer_reject(); /* not adjustable, or at its limit */
                }
                return true;
            }
            moved = ui_menu_model_page(&m->model, e->key.key == STARK_KEY_LEFT ? -1 : +1);
            if (!moved) {
                stark_buzzer_reject(); /* already at that end (STARK-0106) */
            }
            break;
        case STARK_KEY_OK:
            if (e->key.action != STARK_KEY_SHORT) {
                return true;
            }
            if (!ui_menu_model_has_selection(&m->model)) {
                stark_buzzer_reject(); /* nothing selectable */
            } else if (m->on_activate != NULL) {
                m->on_activate(ui_menu_model_selected(&m->model), m->ctx);
            }
            return true;
        case STARK_KEY_BACK:
            return false; /* stark_ui pops */
    }
    if (moved) {
        selection_changed(m, old_sel, old_top);
    }
    return true;
}

void ui_menu_init(ui_menu_t *m, const char *title, const ui_menu_item_t *items, size_t count,
                  ui_menu_activate_fn on_activate, void *ctx)
{
    if (m == NULL) {
        return;
    }
    *m = (ui_menu_t){
        .screen = {.name = title, .on_event = menu_event, .on_render = menu_render, .state = m},
        .items = items,
        .count = items != NULL ? count : 0,
        .on_activate = on_activate,
        .ctx = ctx,
    };
    ui_menu_model_init(&m->model, m->count, visible_rows(), item_enabled, m);
}

void ui_menu_refresh(ui_menu_t *m)
{
    bool has = ui_menu_model_has_selection(&m->model);
    if (has && !item_enabled(ui_menu_model_selected(&m->model), m)) {
        has = ui_menu_model_move(&m->model, 1);
        if (has) { /* no click: the user did not press anything */
            size_t sel = ui_menu_model_selected(&m->model);
            STARK_LOGI("menu", "sel=%u \"%s\"", (unsigned)sel, m->items[sel].label);
        }
    }
    if (!has) {
        ui_menu_model_init(&m->model, m->count, visible_rows(), item_enabled, m);
    }
    stark_ui_invalidate(&m->screen, list_rect());
}
