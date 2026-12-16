/*
 * ui_port_narrow.h — host UI test port: checks for the 240x240 panel of the breadboard kit
 * (TASKS.md STARK-1602). A narrow suite calls ui_port_narrow_begin() before stark_display_init()
 * and then asserts, per screen, that nothing was drawn right of the panel and that the text it
 * names is on screen whole: every glyph of it, bit for bit, where the layout puts it.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "gfx_font.h"

#define UI_PORT_NARROW_W 240

/* Sets the fake panel to UI_PORT_NARROW_W columns. Call before stark_display_init(). */
void ui_port_narrow_begin(void);

/* Every column right of the panel is still UI_PORT_POISON; with `painted`, every pixel on the
 * panel was drawn (a screen that may draw UI_PORT_POISON itself, colour bars, passes false). */
void ui_port_narrow_assert_inside(const char *screen, bool painted);

/* `text` in `font` is on screen whole at (x, y) in fg on bg: the pixels of its box match a
 * reference rendering, and the box ends on the panel. */
void ui_port_narrow_assert_text(const char *screen, const gfx_font_t *font, int16_t x, int16_t y,
                                const char *text, uint16_t fg, uint16_t bg);

/* The menu row on screen row `row` (0 = first under the status bar) shows `label` at `label_x`
 * (STARK_THEME_TEXT_X, or past an icon) and, unless NULL, `value` right-aligned against the row's
 * inset, both whole; `selected` picks the selection colours, `scrollbar` the row's narrower width
 * when the list overflows. A NULL label checks the value alone (a label the row clips). */
void ui_port_narrow_assert_row(const char *screen, size_t row, int16_t label_x, const char *label,
                               const char *value, bool selected, bool scrollbar);

/* ui_port_narrow_assert_row() in the given colours: a disabled or information row. */
void ui_port_narrow_assert_row_in(const char *screen, size_t row, int16_t label_x,
                                  const char *label, const char *value, uint16_t fg, uint16_t bg,
                                  bool scrollbar);

/* The scroll bar is drawn in the panel's last STARK_THEME_SCROLLBAR_W columns, thumb included. */
void ui_port_narrow_assert_scrollbar(const char *screen);

/* The open dialog: its box keeps UI_DIALOG_MARGIN each side, and its title, every line of
 * `message` (wrapped as the dialog wraps it, none dropped) and `hint` are on screen whole. */
void ui_port_narrow_assert_dialog(const char *screen, const char *title, const char *message,
                                  const char *hint);
