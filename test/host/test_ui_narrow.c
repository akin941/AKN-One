/*
 * test_ui_narrow.c — the launcher, the status bar, the dialog and the V0 app screens on a
 * 240x240 panel (TASKS.md AKN-1602, the breadboard kit). The same production code as
 * test_ui_apps.c and test_ui_dialog.c, with the fake panel 240 columns wide: nothing is drawn
 * right of it, every value-carrying piece of text is on screen whole, and the list keeps its
 * nine rows and moves its selection exactly as on 320x240. The app suites that need their own
 * fakes are test_ui_narrow_<app>.c.
 */
#include <stdio.h>
#include <string.h>
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_dialog_layout.h"
#include "ui_menu.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const akn_app_t app_inputtest;
extern const akn_app_t app_buzzertest;
extern const akn_app_t app_displaytest;
extern const akn_app_t app_apptest;
static const akn_app_t *const k_apps[] = {&app_inputtest, &app_displaytest, &app_buzzertest,
                                            &app_apptest};

#define ICON_LABEL_X (AKN_THEME_TEXT_X + UI_MENU_ICON_SIZE + AKN_THEME_ICON_GAP)

static bool s_ready;

void setUp(void)
{
    if (!s_ready) {
        hal_host_set_now_us(0);
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, sizeof k_apps / sizeof k_apps[0]));
        akn_ui_tick();
        s_ready = true;
    }
}

void tearDown(void)
{
    (void)akn_ui_pop_to_root();
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    akn_ui_tick();
}

static void title_is(const char *screen, const char *title)
{
    ui_port_narrow_assert_text(screen, &gfx_font_mono16, AKN_THEME_TITLE_X, 0, title,
                               AKN_THEME_STATUS_FG, AKN_THEME_STATUS_BG);
}

static void test_the_panel_and_the_text_columns(void)
{
    TEST_ASSERT_EQUAL_INT16(UI_PORT_NARROW_W, akn_ui_content_rect().w);
    TEST_ASSERT_EQUAL_INT16(UI_PORT_H - AKN_THEME_STATUSBAR_H, akn_ui_content_rect().h);
    TEST_ASSERT_EQUAL_INT16(28, akn_ui_text_cols(gfx_font_mono16.w, false));
    TEST_ASSERT_EQUAL_INT16(27, akn_ui_text_cols(gfx_font_mono16.w, true));
    TEST_ASSERT_EQUAL_INT16(37, akn_ui_text_cols(gfx_font_mono10.w, false));
}

/* The launcher and the status bar: the category list, then Developer's apps past their icons. */
static void test_the_launcher_and_the_status_bar(void)
{
    const char *s = "launcher";
    ui_port_narrow_assert_inside(s, true);
    title_is(s, "AKN ONE");
    ui_port_narrow_assert_row(s, 0, AKN_THEME_TEXT_X, "Developer (4)", NULL, true, false);

    ui_port_reset_records();
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("developer", true);
    title_is("developer", "Developer");
    ui_port_narrow_assert_row("developer", 0, ICON_LABEL_X, "App Test", NULL, true, false);
    ui_port_narrow_assert_row("developer", 1, ICON_LABEL_X, "Buzzer Test", NULL, false, false);
    ui_port_narrow_assert_row("developer", 2, ICON_LABEL_X, "Display Test", NULL, false, false);
    ui_port_narrow_assert_row("developer", 3, ICON_LABEL_X, "Input Test", NULL, false, false);

    ui_port_reset_records();
    press(AKN_KEY_DOWN);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=1 \"Buzzer Test\""));
    ui_port_narrow_assert_row("developer", 0, ICON_LABEL_X, "App Test", NULL, false, false);
    ui_port_narrow_assert_row("developer", 1, ICON_LABEL_X, "Buzzer Test", NULL, true, false);
    press(AKN_KEY_UP);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=0 \"App Test\""));
    ui_port_narrow_assert_inside("developer", true);

    /* BACK pops to the category list with its selection kept. */
    press(AKN_KEY_BACK);
    ui_port_narrow_assert_inside(s, true);
    title_is(s, "AKN ONE");
    ui_port_narrow_assert_row(s, 0, AKN_THEME_TEXT_X, "Developer (4)", NULL, true, false);
}

static void test_the_buzzer_test_list(void)
{
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("buzzertest"));
    akn_ui_tick();
    const char *s = "buzzertest";
    ui_port_narrow_assert_inside(s, true);
    title_is(s, "Buzzer Test");
    ui_port_narrow_assert_row(s, 0, AKN_THEME_TEXT_X, "440 Hz  (A4)", NULL, true, false);
    ui_port_narrow_assert_row(s, 4, AKN_THEME_TEXT_X, "Melody", NULL, false, false);
}

static void test_the_input_test_rows(void)
{
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("inputtest"));
    akn_ui_tick();
    press(AKN_KEY_RIGHT);
    const char *s = "inputtest";
    ui_port_narrow_assert_inside(s, true);
    title_is(s, "Input Test");
    const int16_t y0 = (int16_t)(AKN_THEME_STATUSBAR_H + 8 + 6);
    ui_port_narrow_assert_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, y0,
                               "UP     up   -        n=0", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, (int16_t)(y0 + 3 * 28),
                               "RIGHT  up   short    n=1", AKN_THEME_FG, AKN_THEME_BG);
}

/* The colour bars may draw UI_PORT_POISON's magenta themselves: only the right side is checked
 * for that, and the text below the pattern whole. */
static void test_the_display_test_pattern_and_its_text(void)
{
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("displaytest"));
    akn_ui_tick();
    const char *s = "displaytest";
    ui_port_narrow_assert_inside(s, false);
    const int16_t cy = AKN_THEME_STATUSBAR_H;
    ui_port_narrow_assert_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, (int16_t)(cy + 146),
                               "Quick brown fox 0123456789", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X, (int16_t)(cy + 164),
                               "ÇĞİÖŞÜ çğıöşü äéñß", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text(s, &gfx_font_mono10, AKN_THEME_TEXT_X, (int16_t)(cy + 184),
                               "ÇĞİÖŞÜ çğıöşü äéñß", AKN_THEME_FG, AKN_THEME_BG);
    /* the bars share the panel: eight of 30 px, the last one ending at the edge */
    TEST_ASSERT_EQUAL_HEX16(GFX_RGB565(255, 0, 0), ui_port_pixel(0, cy));
    TEST_ASSERT_EQUAL_HEX16(GFX_RGB565(0, 0, 0), ui_port_pixel(UI_PORT_NARROW_W - 1, cy));
    TEST_ASSERT_EQUAL_HEX16(GFX_RGB565(255, 255, 255), ui_port_pixel(UI_PORT_NARROW_W - 31, cy));
}

static void test_the_confirm_and_the_alert_dialogs(void)
{
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("apptest"));
    akn_ui_tick();
    ui_port_narrow_assert_row("apptest", 0, AKN_THEME_TEXT_X, "Confirm dialog", NULL, true,
                              false);
    ui_port_reset_records();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Confirm\""));
    ui_port_narrow_assert_dialog("confirm", "Confirm", "Run the confirmed action? (App Test)",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: cancel"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("alert", "Alert", "This is an alert. OK or BACK closes it.",
                                 "OK: close");
    press(AKN_KEY_OK);
}

/* The longest message a dialog takes, in words, is read whole in the narrow box. */
static void test_a_full_length_message_is_read_whole(void)
{
    char msg[UI_DIALOG_MSG_MAX];
    size_t n = 0;
    while (n + 8 < sizeof msg) {
        memcpy(msg + n, "abcdefg ", 8);
        n += 8;
    }
    msg[n - 1] = '\0';
    ui_dialog_layout_t l;
    ui_dialog_layout_panel(&gfx_font_mono16, &gfx_font_mono16, &gfx_font_mono10, "T", msg,
                           akn_ui_content_rect(), &l);
    TEST_ASSERT_EQUAL_INT16(gfx_text_lines(&gfx_font_mono16, msg, l.body.w), l.lines);
    TEST_ASSERT_TRUE(l.box.y >= akn_ui_content_rect().y);
    TEST_ASSERT_TRUE(l.box.y + l.box.h <= UI_PORT_H);
}

static const ui_menu_item_t k_clip_items[] = {
    {.label = "File uart_send.txt"},
    {.label = "A long label of many cells!"},
    {.label = "Hidden"},
};

static const char *clip_value(size_t index, void *ctx)
{
    (void)ctx;
    static const char *const v[] = {"sending...", "12", "a value wider than the whole row"};
    return index < 3 ? v[index] : NULL;
}

/* The menu's own rule on a narrow row: a label that would run into its value keeps its whole
 * glyphs up to one cell before it, and a value wider than the row starts at the inset. */
static void test_a_label_gives_way_to_its_value(void)
{
    static ui_menu_t m;
    ui_menu_init(&m, "Clip", k_clip_items, 3, NULL, NULL);
    m.value = clip_value;
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_push(&m.screen));
    akn_ui_tick();
    const char *s = "clip";
    ui_port_narrow_assert_inside(s, true);
    const int16_t y0 = AKN_THEME_STATUSBAR_H + AKN_THEME_ROW_TEXT_Y;
    /* "sending..." starts at 152: 17 cells of the label, then one empty cell */
    ui_port_narrow_assert_row(s, 0, AKN_THEME_TEXT_X, "File uart_send.tx", "sending...", true,
                              false);
    ui_port_narrow_assert_text(s, &gfx_font_mono16, 144, y0, " ", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_row(s, 1, AKN_THEME_TEXT_X, "A long label of many cell", "12", false,
                              false);
    ui_port_narrow_assert_text(s, &gfx_font_mono16, 208, (int16_t)(y0 + AKN_THEME_ROW_H), " ",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text(s, &gfx_font_mono16, AKN_THEME_TEXT_X,
                               (int16_t)(y0 + 2 * AKN_THEME_ROW_H),
                               "a value wider than the whole ", AKN_THEME_FG, AKN_THEME_BG);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_panel_and_the_text_columns);
    RUN_TEST(test_a_label_gives_way_to_its_value);
    RUN_TEST(test_the_launcher_and_the_status_bar);
    RUN_TEST(test_the_buzzer_test_list);
    RUN_TEST(test_the_input_test_rows);
    RUN_TEST(test_the_display_test_pattern_and_its_text);
    RUN_TEST(test_the_confirm_and_the_alert_dialogs);
    RUN_TEST(test_a_full_length_message_is_read_whole);
    return UNITY_END();
}
