/*
 * app_crypto.c — Crypto (TASKS.md AKN-0018 AC 3): local utility tools
 * SHA-256, SHA-512, MD5 (legacy), Base64 encode/decode, HEX encode/decode
 * and random bytes from the platform RNG. Every calculation is in the pure
 * crypto_core; inputs stay on screen and are never logged. All tools are
 * local; no data leaves the device.
 */
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "gfx_font.h"
#include "akn_app.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "crypto_rng.h"
#include "crypto_views.h"

#define MENU_ROWS   CV_TOOL_COUNT
#define ROW_PITCH   24
#define LINE_PITCH  12

typedef enum { MODE_MENU = 0, MODE_EDIT, MODE_RESULT } app_mode_t;

static akn_screen_t s_screen;
static app_mode_t s_mode;
static crypto_tool_t s_tool;
static size_t s_menu_row;
static char s_input[CV_INPUT_MAX + 1];
static size_t s_input_len;
static size_t s_cursor;
static char s_edit_error[24];
static EXT_RAM_BSS_ATTR char s_lines[CV_LINES_MAX][CV_LINE_CHARS];
static size_t s_line_count;
static size_t s_scroll;

static void invalidate_all(void)
{
    akn_ui_invalidate(&s_screen, akn_ui_content_rect());
}

static void editor_display(char *out, size_t n)
{
    const size_t win = 18u;
    size_t start = s_cursor > win / 2u ? s_cursor - win / 2u : 0u;
    size_t stop = start + win;
    if (stop > s_input_len) {
        stop = s_input_len;
    }
    size_t o = 0u;
    for (size_t i = start; i < stop && o + 4u < n; i++) {
        char c = s_input[i];
        if (c < 0x20u || c > 0x7Eu) {
            c = '.';
        }
        if (i == s_cursor) {
            out[o++] = '[';
            out[o++] = c;
            out[o++] = ']';
        } else {
            out[o++] = c;
        }
    }
    if (s_cursor == s_input_len && o + 4u < n) {
        out[o++] = '[';
        out[o++] = '_';
        out[o++] = ']';
    }
    out[o] = '\0';
}

static int alphabet_index(const char *alpha, char c)
{
    const char *p = strchr(alpha, c);
    return p != NULL ? (int)(p - alpha) : -1;
}

static void edit_adjust(int dir)
{
    const cv_tool_desc_t *d = cv_tool_desc(s_tool);
    const char *alpha = d != NULL ? d->alphabet : "abcdefghijklmnopqrstuvwxyz0123456789";
    size_t alen = strlen(alpha);
    s_edit_error[0] = '\0';
    if (s_cursor < s_input_len) {
        int idx = alphabet_index(alpha, s_input[s_cursor]);
        size_t base = idx < 0 ? 0u : (size_t)idx;
        size_t next = dir > 0 ? (base + 1u) % alen : (base + alen - 1u) % alen;
        s_input[s_cursor] = alpha[next];
        return;
    }
    if (s_input_len < CV_INPUT_MAX) {
        s_input[s_input_len++] = alpha[0];
        s_input[s_input_len] = '\0';
        s_cursor = s_input_len - 1u;
    }
}

static void edit_delete(void)
{
    if (s_input_len == 0u) {
        return;
    }
    s_edit_error[0] = '\0';
    if (s_cursor >= s_input_len) {
        s_cursor = s_input_len - 1u;
    }
    memmove(&s_input[s_cursor], &s_input[s_cursor + 1u], s_input_len - s_cursor - 1u);
    s_input_len--;
    s_input[s_input_len] = '\0';
    if (s_cursor > s_input_len) {
        s_cursor = s_input_len;
    }
}

static void open_tool(void)
{
    const cv_tool_desc_t *d = cv_tool_desc(s_tool);
    if (d == NULL) {
        return;
    }
    if (d->needs_input) {
        (void)snprintf(s_input, sizeof s_input, "%s", d->default_input);
        s_input_len = strlen(s_input);
        s_cursor = s_input_len;
        s_edit_error[0] = '\0';
        s_mode = MODE_EDIT;
        AKN_LOGI("crypto", "edit %s", d->token);
    } else {
        s_input[0] = '\0';
        s_input_len = 0u;
        s_mode = MODE_RESULT;
        uint8_t random[CV_RANDOM_BYTES];
        akn_err_t err = crypto_rng_fill(random, sizeof random);
        int cols = (int)akn_ui_text_cols(gfx_font_mono10.w, false);
        if (err != AKN_OK) {
            AKN_LOGW("crypto", "random error=%s", akn_err_str(err));
            s_line_count = cv_format_lines(s_tool, "", NULL, 0u, cols, s_lines);
        } else {
            s_line_count = cv_format_lines(s_tool, "", random, sizeof random, cols, s_lines);
            AKN_LOGI("crypto", "random bytes=%u", (unsigned)sizeof random);
        }
        s_scroll = 0u;
    }
    invalidate_all();
}

static void run_input_tool(void)
{
    const cv_tool_desc_t *d = cv_tool_desc(s_tool);
    if (d == NULL) {
        return;
    }
    s_input[s_input_len] = '\0';
    int cols = (int)akn_ui_text_cols(gfx_font_mono10.w, false);
    s_line_count = cv_format_lines(s_tool, s_input, NULL, 0u, cols, s_lines);
    size_t in_len = s_input_len;
    if (s_line_count > 0u && strncmp(s_lines[0], "error:", 6) == 0) {
        AKN_LOGW("crypto", "%s error len=%u", d->token, (unsigned)in_len);
    } else if (s_tool == CV_B64_DECODE || s_tool == CV_HEX_DECODE) {
        bool bad = false;
        for (size_t i = 0; i < s_line_count; i++) {
            if (strncmp(s_lines[i], "error:", 6) == 0) {
                bad = true;
            }
        }
        if (bad) {
            AKN_LOGW("crypto", "%s error len=%u", d->token, (unsigned)in_len);
        } else {
            AKN_LOGI("crypto", "%s len=%u", d->token, (unsigned)in_len);
        }
    } else {
        AKN_LOGI("crypto", "%s len=%u", d->token, (unsigned)in_len);
    }
    s_scroll = 0u;
    s_mode = MODE_RESULT;
    invalidate_all();
}

static void draw_menu(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    for (size_t i = 0; i < MENU_ROWS; i++) {
        const cv_tool_desc_t *d = cv_tool_desc((crypto_tool_t)i);
        int16_t y = (int16_t)(c.y + (int16_t)(i * ROW_PITCH));
        bool sel = i == s_menu_row;
        uint16_t bg = sel ? AKN_THEME_SEL_BG : AKN_THEME_BG;
        uint16_t fg = sel ? AKN_THEME_SEL_FG : AKN_THEME_FG;
        if (sel) {
            gfx_fill(s, (gfx_rect_t){0, y, c.w, ROW_PITCH}, bg);
        }
        (void)gfx_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X,
                       (int16_t)(y + AKN_THEME_ROW_TEXT_Y), d->label, fg, bg, true);
    }
    const char *foot = "UP/DN  OK open";
    (void)gfx_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(c.y + c.h - 12), foot,
                   AKN_THEME_DISABLED, AKN_THEME_BG, true);
}

static void draw_editor(gfx_surface_t *s)
{
    const cv_tool_desc_t *d = cv_tool_desc(s_tool);
    gfx_rect_t c = akn_ui_content_rect();
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    (void)gfx_text(s, &gfx_font_mono16, x, y, d != NULL ? d->label : "Crypto",
                   AKN_THEME_ACCENT, AKN_THEME_BG, true);
    y = (int16_t)(y + 22);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "Input (text)", AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 14);
    char disp[18u * 4u];
    editor_display(disp, sizeof disp);
    (void)gfx_text(s, &gfx_font_mono16, x, y, disp, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 22);
    char line[48];
    (void)snprintf(line, sizeof line, "len %u/%u", (unsigned)s_input_len,
                   (unsigned)CV_INPUT_MAX);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 14);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "L/R move  U/D char", AKN_THEME_FG, AKN_THEME_BG,
                   true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "Hold OK delete", AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "OK run  BACK cancel", AKN_THEME_FG, AKN_THEME_BG,
                   true);
    if (s_edit_error[0] != '\0') {
        y = (int16_t)(y + 14);
        (void)gfx_text(s, &gfx_font_mono10, x, y, s_edit_error, AKN_THEME_ERROR, AKN_THEME_BG,
                       true);
    }
}

static size_t result_visible(void)
{
    gfx_rect_t c = akn_ui_content_rect();
    int32_t h = (int32_t)c.h - 4 - 14;
    if (h < LINE_PITCH) {
        h = LINE_PITCH;
    }
    return (size_t)(h / LINE_PITCH);
}

static void draw_result(gfx_surface_t *s)
{
    gfx_rect_t c = akn_ui_content_rect();
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    size_t vis = result_visible();
    for (size_t i = 0; i < vis && s_scroll + i < s_line_count; i++) {
        uint16_t fg = strncmp(s_lines[s_scroll + i], "error:", 6) == 0 ? AKN_THEME_ERROR
                                                                       : AKN_THEME_FG;
        (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(y + (int16_t)(i * LINE_PITCH)),
                       s_lines[s_scroll + i], fg, AKN_THEME_BG, true);
    }
    char foot[48];
    size_t first = s_scroll + 1u;
    size_t last = s_scroll + vis;
    if (last > s_line_count) {
        last = s_line_count;
    }
    if (s_line_count == 0u) {
        first = 0u;
    }
    (void)snprintf(foot, sizeof foot, "%u-%u/%u  OK menu", (unsigned)first, (unsigned)last,
                   (unsigned)s_line_count);
    (void)gfx_text(s, &gfx_font_mono10, x, (int16_t)(c.y + c.h - 12), foot, AKN_THEME_DISABLED,
                   AKN_THEME_BG, true);
}

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_fill(s, akn_ui_content_rect(), AKN_THEME_BG);
    if (s_mode == MODE_EDIT) {
        draw_editor(s);
    } else if (s_mode == MODE_RESULT) {
        draw_result(s);
    } else {
        draw_menu(s);
    }
}

static bool app_event(akn_screen_t *self, const akn_event_t *e)
{
    (void)self;
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    akn_key_t key = (akn_key_t)e->key.key;
    bool rep = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    bool short_press = e->key.action == AKN_KEY_SHORT;

    if (s_mode == MODE_EDIT) {
        if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && rep) {
            edit_adjust(key == AKN_KEY_DOWN ? 1 : -1);
            invalidate_all();
            return true;
        }
        if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && rep) {
            if (key == AKN_KEY_LEFT && s_cursor > 0u) {
                s_cursor--;
            } else if (key == AKN_KEY_RIGHT && s_cursor < s_input_len) {
                s_cursor++;
            }
            invalidate_all();
            return true;
        }
        if (key == AKN_KEY_OK) {
            if (short_press) {
                run_input_tool();
            } else if (e->key.action == AKN_KEY_LONG) {
                edit_delete();
                invalidate_all();
            }
            return true;
        }
        if (key == AKN_KEY_BACK && short_press) {
            AKN_LOGI("crypto", "edit cancelled");
            s_mode = MODE_MENU;
            invalidate_all();
            return true;
        }
        return true;
    }

    if (s_mode == MODE_RESULT) {
        if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && rep) {
            size_t vis = result_visible();
            size_t max = s_line_count > vis ? s_line_count - vis : 0u;
            if (key == AKN_KEY_DOWN && s_scroll < max) {
                s_scroll++;
            } else if (key == AKN_KEY_UP && s_scroll > 0u) {
                s_scroll--;
            }
            invalidate_all();
        } else if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && rep) {
            size_t vis = result_visible();
            size_t max = s_line_count > vis ? s_line_count - vis : 0u;
            if (key == AKN_KEY_RIGHT) {
                s_scroll = s_scroll + vis < max ? s_scroll + vis : max;
            } else {
                s_scroll = s_scroll > vis ? s_scroll - vis : 0u;
            }
            invalidate_all();
        } else if ((key == AKN_KEY_OK || key == AKN_KEY_BACK) && short_press) {
            s_mode = MODE_MENU;
            invalidate_all();
        }
        return true;
    }

    if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && rep) {
        if (key == AKN_KEY_DOWN) {
            s_menu_row = (s_menu_row + 1u) % MENU_ROWS;
        } else {
            s_menu_row = (s_menu_row + MENU_ROWS - 1u) % MENU_ROWS;
        }
        invalidate_all();
        return true;
    }
    if (key == AKN_KEY_OK && short_press) {
        s_tool = (crypto_tool_t)s_menu_row;
        open_tool();
        return true;
    }
    if (key == AKN_KEY_BACK) {
        return false; /* akn_ui pops the app */
    }
    return true;
}

static akn_screen_t *crypto_screen(void *state)
{
    (void)state;
    s_mode = MODE_MENU;
    s_menu_row = 0u;
    s_tool = CV_SHA256;
    s_line_count = 0u;
    s_scroll = 0u;
    s_screen =
        (akn_screen_t){.name = "Crypto", .on_event = app_event, .on_render = app_render};
    return &s_screen;
}

/* Launcher icon (16x16, 1bpp — ui_menu.h): a key. */
static const uint8_t k_icon[32] = {
    0x07, 0xE0, 0x08, 0x10, 0x10, 0x08, 0x12, 0x48, 0x10, 0x08, 0x08, 0x10, 0x07, 0xE0, 0x00, 0x00,
    0x03, 0x00, 0x0C, 0x00, 0x10, 0x00, 0x20, 0x00, 0x30, 0x00, 0x28, 0x00, 0x24, 0x00, 0x00, 0x00,
};

const akn_app_t app_crypto = {
    .id = "crypto",
    .title = "Crypto",
    .category = "Tools",
    .screen = crypto_screen,
    .icon = k_icon,
};
