/*
 * ir_edit.c — the profile-name editor (TASKS.md AKN-0015): a small modal
 * screen over the IR app's menu for `Save as...` and `Rename`. LEFT/RIGHT
 * move the cursor, UP/DOWN change the character (appending at the end),
 * OK confirms (validated by ir_profile_build), OK held deletes, BACK cancels.
 */
#include <stdio.h>
#include <string.h>
#include "esp_attr.h"
#include "gfx_font.h"
#include "akn_input.h"
#include "akn_log.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "irapp.h"

#define EDIT_ALPHABET \
    "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-_."
#define EDIT_ALPHABET_LEN (sizeof EDIT_ALPHABET - 1u)
#define EDIT_DISP_CHARS   20u

typedef enum { EDIT_SAVE_AS, EDIT_RENAME } edit_kind_t;

static akn_screen_t s_screen;
static edit_kind_t s_kind;
static char s_buf[IR_PROFILE_BASE_MAX + 1];
static size_t s_len;
static size_t s_cursor;
static char s_error[24];
static bool s_open;
static EXT_RAM_BSS_ATTR ir_signal_t s_pending_sig;
static char s_rename_from[IR_PROFILE_NAME_MAX + 1];

static int alphabet_index(char c)
{
    for (size_t i = 0; i < EDIT_ALPHABET_LEN; i++) {
        if (EDIT_ALPHABET[i] == c) {
            return (int)i;
        }
    }
    return -1;
}

static void invalidate(akn_screen_t *self)
{
    akn_ui_invalidate(self, akn_ui_content_rect());
}

static void adjust_char(int dir)
{
    s_error[0] = '\0';
    if (s_cursor < s_len) {
        int idx = alphabet_index(s_buf[s_cursor]);
        size_t base = idx < 0 ? 0u : (size_t)idx;
        size_t next = dir > 0 ? (base + 1u) % EDIT_ALPHABET_LEN
                              : (base + EDIT_ALPHABET_LEN - 1u) % EDIT_ALPHABET_LEN;
        s_buf[s_cursor] = EDIT_ALPHABET[next];
        return;
    }
    if (s_len < IR_PROFILE_BASE_MAX) {
        s_buf[s_len++] = EDIT_ALPHABET[0];
        s_buf[s_len] = '\0';
        s_cursor = s_len - 1u;
    }
}

static void delete_char(void)
{
    if (s_len == 0) {
        return;
    }
    s_error[0] = '\0';
    if (s_cursor >= s_len) {
        s_cursor = s_len - 1u;
    }
    memmove(&s_buf[s_cursor], &s_buf[s_cursor + 1u], s_len - s_cursor - 1u);
    s_len--;
    s_buf[s_len] = '\0';
    if (s_cursor > s_len) {
        s_cursor = s_len;
    }
}

static void edit_exit(akn_screen_t *self)
{
    (void)self;
    s_open = false;
}

static void confirm(void)
{
    char full[IR_PROFILE_NAME_MAX + 1];
    const char *why = NULL;
    if (ir_profile_build(s_buf, full, sizeof full, &why) != AKN_OK) {
        (void)snprintf(s_error, sizeof s_error, "invalid: %s", why != NULL ? why : "name");
        AKN_LOGW("irapp", "name rejected: %s", why != NULL ? why : "invalid");
        invalidate(&s_screen);
        return;
    }
    char base[IR_PROFILE_BASE_MAX + 1];
    (void)snprintf(base, sizeof base, "%s", s_buf);
    edit_kind_t kind = s_kind;
    (void)akn_ui_pop(); /* -> edit_exit() */
    if (kind == EDIT_SAVE_AS) {
        irbrowse_save_as(&s_pending_sig, base);
    } else {
        irbrowse_rename(s_rename_from, base);
    }
}

static bool edit_event(akn_screen_t *self, const akn_event_t *e)
{
    if (e->type != AKN_EVT_KEY) {
        return false;
    }
    akn_key_t key = (akn_key_t)e->key.key;
    bool rep = e->key.action == AKN_KEY_PRESS || e->key.action == AKN_KEY_REPEAT;
    if ((key == AKN_KEY_UP || key == AKN_KEY_DOWN) && rep) {
        adjust_char(key == AKN_KEY_DOWN ? 1 : -1);
        invalidate(self);
        return true;
    }
    if ((key == AKN_KEY_LEFT || key == AKN_KEY_RIGHT) && rep) {
        if (key == AKN_KEY_LEFT && s_cursor > 0) {
            s_cursor--;
        } else if (key == AKN_KEY_RIGHT && s_cursor < s_len) {
            s_cursor++;
        }
        invalidate(self);
        return true;
    }
    if (key == AKN_KEY_OK) {
        if (e->key.action == AKN_KEY_SHORT) {
            confirm();
        } else if (e->key.action == AKN_KEY_LONG) {
            delete_char();
            invalidate(self);
        }
        return true;
    }
    if (key == AKN_KEY_BACK && e->key.action == AKN_KEY_SHORT) {
        AKN_LOGI("irapp", "edit cancelled");
        (void)akn_ui_pop(); /* -> edit_exit() */
        return true;
    }
    return true; /* every key is the editor's while it is open */
}

static void display(char *out, size_t n)
{
    size_t start = s_cursor > EDIT_DISP_CHARS / 2u ? s_cursor - EDIT_DISP_CHARS / 2u : 0u;
    size_t stop = start + EDIT_DISP_CHARS;
    if (stop > s_len) {
        stop = s_len;
    }
    size_t o = 0;
    for (size_t i = start; i < stop && o + 4u < n; i++) {
        if (i == s_cursor) {
            out[o++] = '[';
            out[o++] = s_buf[i];
            out[o++] = ']';
        } else {
            out[o++] = s_buf[i];
        }
    }
    if (s_cursor == s_len && o + 4u < n) {
        out[o++] = '[';
        out[o++] = '_';
        out[o++] = ']';
    }
    out[o] = '\0';
}

static void edit_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_rect_t c = akn_ui_content_rect();
    gfx_fill(s, c, AKN_THEME_BG);
    int16_t x = (int16_t)(c.x + AKN_THEME_TEXT_X);
    int16_t y = (int16_t)(c.y + 4);
    const char *title = s_kind == EDIT_SAVE_AS ? "Save IR profile" : "Rename profile";
    (void)gfx_text(s, &gfx_font_mono16, x, y, title, AKN_THEME_ACCENT, AKN_THEME_BG, true);
    y = (int16_t)(y + 22);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "Name (.ir added)", AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 14);
    char disp[EDIT_DISP_CHARS * 3 + 4];
    display(disp, sizeof disp);
    (void)gfx_text(s, &gfx_font_mono16, x, y, disp, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 22);
    char line[40];
    (void)snprintf(line, sizeof line, "len %u/%u", (unsigned)s_len, (unsigned)IR_PROFILE_BASE_MAX);
    (void)gfx_text(s, &gfx_font_mono10, x, y, line, AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 14);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "L/R move  U/D char", AKN_THEME_FG, AKN_THEME_BG,
                   true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "Hold OK: delete", AKN_THEME_FG, AKN_THEME_BG, true);
    y = (int16_t)(y + 12);
    (void)gfx_text(s, &gfx_font_mono10, x, y, "OK save  BACK cancel", AKN_THEME_FG, AKN_THEME_BG,
                   true);
    if (s_error[0] != '\0') {
        y = (int16_t)(y + 14);
        (void)gfx_text(s, &gfx_font_mono10, x, y, s_error, AKN_THEME_ERROR, AKN_THEME_BG, true);
    }
}

static bool open_editor(edit_kind_t kind, const char *initial)
{
    if (s_open) {
        AKN_LOGW("irapp", "edit refused: busy");
        return false;
    }
    s_kind = kind;
    size_t n = initial != NULL ? strlen(initial) : 0u;
    if (n > IR_PROFILE_BASE_MAX) {
        n = IR_PROFILE_BASE_MAX;
    }
    memcpy(s_buf, initial != NULL ? initial : "", n);
    s_buf[n] = '\0';
    s_len = n;
    s_cursor = n;
    s_error[0] = '\0';
    s_screen = (akn_screen_t){
        .name = "IR name", .on_event = edit_event, .on_exit = edit_exit, .on_render = edit_render};
    if (akn_ui_push(&s_screen) != AKN_OK) {
        AKN_LOGW("irapp", "edit failed: UI busy");
        return false;
    }
    s_open = true;
    AKN_LOGI("irapp", "%s prompt", kind == EDIT_SAVE_AS ? "save-as" : "rename");
    return true;
}

void irapp_edit_save_as(const ir_signal_t *s)
{
    s_pending_sig = *s;
    (void)open_editor(EDIT_SAVE_AS, "");
}

void irapp_rename_prompt(const char *name)
{
    char base[IR_PROFILE_BASE_MAX + 1];
    if (!ir_profile_base_of(name, base, sizeof base)) {
        AKN_LOGW("irapp", "rename refused: invalid name");
        return;
    }
    (void)snprintf(s_rename_from, sizeof s_rename_from, "%s", name);
    (void)open_editor(EDIT_RENAME, base);
}

void irapp_edit_cancel(void)
{
    s_open = false;
    s_error[0] = '\0';
}
