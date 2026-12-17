/*
 * akn_theme.h — every colour and layout constant the UI and the apps draw
 * with (TASKS.md AKN-0103; AKN-0017 started it privately as ui_theme.h).
 * Apps use these names and akn_ui_content_rect(), never literal colours,
 * the literal 320/240 or the status-bar height. A constant is added with its
 * first user; values are pinned by test/host/test_ui_apps.c.
 */
#pragma once

#include "akn_gfx.h"

/* Screen content */
#define AKN_THEME_BG           GFX_RGB565(0, 0, 0)
#define AKN_THEME_FG           GFX_RGB565(255, 255, 255)
#define AKN_THEME_ACTIVE       GFX_RGB565(255, 255, 0) /* something live: a held key, a readout */

/* Dialog (AKN-0105) */
#define AKN_THEME_ACCENT       GFX_RGB565(0, 128, 255) /* dialog border, menu headers */

/* Status bar */
#define AKN_THEME_STATUS_BG    GFX_RGB565(0, 64, 128)
#define AKN_THEME_STATUS_FG    GFX_RGB565(255, 255, 255)
#define AKN_THEME_STATUS_DIM   GFX_RGB565(96, 128, 160) /* an inactive indicator (AKN-0202) */
#define AKN_THEME_ERROR        GFX_RGB565(255, 64, 64)  /* a fault the user should notice */

/* List menu (AKN-0018): the selected row is drawn inverted */
#define AKN_THEME_SEL_BG       AKN_THEME_FG
#define AKN_THEME_SEL_FG       AKN_THEME_BG
#define AKN_THEME_DISABLED     GFX_RGB565(96, 96, 96)
#define AKN_THEME_SCROLL_BAR   GFX_RGB565(64, 64, 64)
#define AKN_THEME_SCROLL_THUMB GFX_RGB565(200, 200, 200)

/* Layout */
#define AKN_THEME_STATUSBAR_H  16 /* one gfx_font_mono16 line */
#define AKN_THEME_TITLE_X      4  /* status-bar title inset */
#define AKN_THEME_ROW_H        24 /* one list-menu item */
#define AKN_THEME_TEXT_X       8  /* label / content text inset */
#define AKN_THEME_ROW_TEXT_Y   4  /* (24 - 16) / 2: the font cell centred in its row */
#define AKN_THEME_SCROLLBAR_W  4  /* at the right edge, only when a list overflows */
#define AKN_THEME_ICON_GAP     6  /* between a menu icon and its label */
