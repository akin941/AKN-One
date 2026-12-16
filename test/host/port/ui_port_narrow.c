/*
 * ui_port_narrow.c — host UI test port: the 240x240 checks (TASKS.md STARK-1602). The reference
 * for a piece of text is the production gfx_text() into a scratch surface, compared pixel for
 * pixel with the framebuffer: a glyph the layout cut, moved or overdrew fails.
 */
#include "ui_port_narrow.h"
#include <stdio.h>
#include <string.h>
#include "stark_display.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_dialog_layout.h"
#include "ui_port.h"
#include "unity.h"

#define TEXT_MAX_H 16

static uint16_t s_ref[UI_PORT_NARROW_W * TEXT_MAX_H];

static void fail_at(const char *screen, const char *what, int x, int y)
{
    char msg[160];
    (void)snprintf(msg, sizeof msg, "%s: %s at %d,%d", screen, what, x, y);
    (void)ui_port_dump_ppm("ui_narrow_fail.ppm");
    TEST_FAIL_MESSAGE(msg);
}

void ui_port_narrow_begin(void)
{
    ui_port_set_width(UI_PORT_NARROW_W);
    TEST_ASSERT_EQUAL_INT16(UI_PORT_NARROW_W, stark_display_width());
    TEST_ASSERT_EQUAL_INT16(UI_PORT_H, stark_display_height());
}

void ui_port_narrow_assert_inside(const char *screen, bool painted)
{
    for (int y = 0; y < UI_PORT_H; y++) {
        for (int x = 0; x < UI_PORT_W; x++) {
            bool poison = ui_port_pixel(x, y) == UI_PORT_POISON;
            if (x >= UI_PORT_NARROW_W && !poison) {
                fail_at(screen, "drawn right of the panel", x, y);
            }
            if (x < UI_PORT_NARROW_W && painted && poison) {
                fail_at(screen, "not drawn on the panel", x, y);
            }
        }
    }
}

void ui_port_narrow_assert_text(const char *screen, const gfx_font_t *font, int16_t x, int16_t y,
                                const char *text, uint16_t fg, uint16_t bg)
{
    int16_t w = gfx_text_width(font, text);
    char what[96];
    (void)snprintf(what, sizeof what, "\"%s\" ends off the panel", text);
    if (x < 0 || x + w > UI_PORT_NARROW_W || font->h > TEXT_MAX_H) {
        fail_at(screen, what, x + w, y);
    }
    for (size_t i = 0; i < sizeof s_ref / sizeof s_ref[0]; i++) {
        s_ref[i] = bg;
    }
    gfx_surface_t s;
    gfx_surface_init(&s, s_ref, UI_PORT_NARROW_W, font->h, 0, y);
    (void)gfx_text(&s, font, x, y, text, fg, bg, true);
    (void)snprintf(what, sizeof what, "\"%s\" differs", text);
    for (int dy = 0; dy < font->h; dy++) {
        for (int dx = x; dx < x + w; dx++) {
            if (s_ref[dy * UI_PORT_NARROW_W + dx] != ui_port_pixel(dx, y + dy)) {
                fail_at(screen, what, dx, y + dy);
            }
        }
    }
}

void ui_port_narrow_assert_row(const char *screen, size_t row, int16_t label_x, const char *label,
                               const char *value, bool selected, bool scrollbar)
{
    ui_port_narrow_assert_row_in(screen, row, label_x, label, value,
                                 selected ? STARK_THEME_SEL_FG : STARK_THEME_FG,
                                 selected ? STARK_THEME_SEL_BG : STARK_THEME_BG, scrollbar);
}

void ui_port_narrow_assert_row_in(const char *screen, size_t row, int16_t label_x,
                                  const char *label, const char *value, uint16_t fg, uint16_t bg,
                                  bool scrollbar)
{
    int16_t y =
        (int16_t)(STARK_THEME_STATUSBAR_H + (int)row * STARK_THEME_ROW_H + STARK_THEME_ROW_TEXT_Y);
    int16_t right = (int16_t)(UI_PORT_NARROW_W - (scrollbar ? STARK_THEME_SCROLLBAR_W : 0) -
                              STARK_THEME_TEXT_X);
    if (label != NULL) {
        ui_port_narrow_assert_text(screen, &gfx_font_mono16, label_x, y, label, fg, bg);
    }
    if (value != NULL) {
        int16_t vx = (int16_t)(right - gfx_text_width(&gfx_font_mono16, value));
        if (label != NULL && label_x + gfx_text_width(&gfx_font_mono16, label) > vx) {
            fail_at(screen, "label runs into its value", vx, y);
        }
        ui_port_narrow_assert_text(screen, &gfx_font_mono16, vx, y, value, fg, bg);
    }
    /* the row's right inset: nothing of the label or value reaches it */
    for (int dy = 0; dy < gfx_font_mono16.h; dy++) {
        for (int x = right; x < right + STARK_THEME_TEXT_X; x++) {
            if (ui_port_pixel(x, y + dy) != bg) {
                fail_at(screen, "text in the row's right inset", x, y + dy);
            }
        }
    }
}

void ui_port_narrow_assert_scrollbar(const char *screen)
{
    size_t thumb = 0;
    for (int y = STARK_THEME_STATUSBAR_H; y < UI_PORT_H; y++) {
        for (int x = UI_PORT_NARROW_W - STARK_THEME_SCROLLBAR_W; x < UI_PORT_NARROW_W; x++) {
            uint16_t p = ui_port_pixel(x, y);
            if (p != STARK_THEME_SCROLL_BAR && p != STARK_THEME_SCROLL_THUMB) {
                fail_at(screen, "no scroll bar", x, y);
            }
            thumb += p == STARK_THEME_SCROLL_THUMB ? 1u : 0u;
        }
    }
    TEST_ASSERT_TRUE_MESSAGE(thumb > 0, screen);
}

/* The dialog's box keeps a margin each side and every line of its message, wrapped narrower. */
void ui_port_narrow_assert_dialog(const char *s, const char *title, const char *message,
                                  const char *hint)
{
    ui_dialog_layout_t l;
    ui_dialog_layout_panel(&gfx_font_mono16, &gfx_font_mono16, &gfx_font_mono10, title, message,
                           stark_ui_content_rect(), &l);
    TEST_ASSERT_EQUAL_INT16(UI_DIALOG_MARGIN, l.box.x);
    TEST_ASSERT_EQUAL_INT16(UI_PORT_NARROW_W - 2 * UI_DIALOG_MARGIN, l.box.w);
    TEST_ASSERT_EQUAL_INT16(gfx_text_lines(&gfx_font_mono16, message, l.body.w), l.lines);
    TEST_ASSERT_EQUAL_HEX16(STARK_THEME_ACCENT, ui_port_pixel(l.box.x, l.box.y + 4));
    TEST_ASSERT_EQUAL_HEX16(STARK_THEME_ACCENT, ui_port_pixel(l.box.x + l.box.w - 1, l.box.y + 4));
    ui_port_narrow_assert_text(s, &gfx_font_mono16, l.title.x, l.title.y, title, STARK_THEME_FG,
                               STARK_THEME_BG);
    const char *p = message;
    for (int16_t i = 0; i < l.lines; i++) {
        const char *next = NULL;
        size_t n = gfx_text_line(&gfx_font_mono16, p, l.body.w, &next);
        char line[UI_DIALOG_MSG_MAX];
        TEST_ASSERT_TRUE(n < sizeof line);
        memcpy(line, p, n);
        line[n] = '\0';
        ui_port_narrow_assert_text(s, &gfx_font_mono16, l.body.x,
                                   (int16_t)(l.body.y + i * gfx_font_mono16.h), line,
                                   STARK_THEME_FG, STARK_THEME_BG);
        p = next;
    }
    TEST_ASSERT_EQUAL_CHAR('\0', *p); /* the whole message was shown */
    ui_port_narrow_assert_text(s, &gfx_font_mono10, l.hint.x, l.hint.y, hint, STARK_THEME_DISABLED,
                               STARK_THEME_BG);
    ui_port_narrow_assert_inside(s, true);
}
