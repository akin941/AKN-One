/*
 * ui_menu.h — the list menu widget (TASKS.md AKN-0018, ARCHITECTURE.md
 * §6.7). A menu is a screen: initialise it, then akn_ui_push(&m->screen).
 * Selection arithmetic is ui_menu_model.h; this renders it and routes keys.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_ui.h"
#include "ui_menu_model.h"

/* Menu icons: 16x16, 1bpp, gfx_blit_1bpp() layout (2 bytes per row, MSB
 * leftmost) — 32 bytes. */
#define UI_MENU_ICON_SIZE 16

typedef struct {
    const char *label;
    bool disabled;       /* shown dimmed, never selected (a rendering state only) */
    bool header;         /* a section title: accent colour, never selected (AKN-0107) */
    const uint8_t *icon; /* optional UI_MENU_ICON_SIZE² 1bpp icon (NULL: none) */
} ui_menu_item_t;

/* OK (short press) on the selected item. */
typedef void (*ui_menu_activate_fn)(size_t index, void *ctx);

/* Optional value column (AKN-0205): text drawn right-aligned on the row,
 * NULL for none. */
typedef const char *(*ui_menu_value_fn)(size_t index, void *ctx);

/* Optional LEFT/RIGHT handler (AKN-0205): dir -1 / +1 on the selected
 * item; true when its value changed (the row is repainted). */
typedef bool (*ui_menu_adjust_fn)(size_t index, int dir, void *ctx);

typedef struct {
    akn_screen_t screen; /* push this; its name is the menu's title */
    const ui_menu_item_t *items;
    size_t count;
    ui_menu_activate_fn on_activate; /* optional */
    ui_menu_value_fn value;          /* optional; set after ui_menu_init() */
    ui_menu_adjust_fn adjust;        /* optional; set after ui_menu_init() */
    void *ctx;
    ui_menu_model_t model; /* private */
} ui_menu_t;

/*
 * items must outlive the menu. Rows are 24 px below the status bar (nine
 * visible on 320x240 and on 240x240) with the selection inverted and a scroll indicator at
 * the right edge while the list overflows. Header rows are drawn in the
 * accent colour and skipped like disabled ones; when any item has an icon,
 * icons sit at the text inset and every label shifts right past them. Keys: UP/DOWN (press and
 * repeat) move with wrap, LEFT/RIGHT page by one window, OK activates;
 * BACK is left to akn_ui (pop). With `adjust` set, LEFT/RIGHT (press and
 * repeat) adjust the selected item instead of paging (a refusal buzzes);
 * with `value` set, each row shows its value right-aligned — a menu with
 * neither renders exactly as before (AKN-0205). A label that would run
 * into its value (a narrow panel, AKN-1602) keeps its whole glyphs up to
 * one cell before the value; a value wider than the row starts at the label
 * inset and loses its end. Every selection change logs
 * `menu: sel=<n> "<label>"` at INFO and repaints only the two rows involved
 * unless the window scrolled.
 */
void ui_menu_init(ui_menu_t *m, const char *title, const ui_menu_item_t *items, size_t count,
                  ui_menu_activate_fn on_activate, void *ctx);

/*
 * After a change to items[].disabled (AKN-0505): the selection stays on its
 * row if that is still enabled, otherwise moves to the next enabled one
 * (logged like any move), and the list repaints.
 */
void ui_menu_refresh(ui_menu_t *m);

/*
 * Puts the selection on `index` when that row is enabled (AKN-0026: the
 * launcher restores the selected category after a capability change rebuilt
 * its rows). Silent — no click buzz and no `menu: sel=` line — and repaints
 * the list; true when the selection moved or became valid. A disabled or
 * out-of-range index changes nothing and returns false.
 */
bool ui_menu_select(ui_menu_t *m, size_t index);
