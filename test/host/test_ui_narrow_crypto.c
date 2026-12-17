/*
 * test_ui_narrow_crypto.c — the Crypto app on the 240x240 panel (TASKS.md
 * AKN-0018 AC 5): every result line whole (37 cells in mono10) and the
 * menu/editor text inside the panel.
 */
#include <stdio.h>
#include <string.h>
#include "gfx_font.h"
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_crypto.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const akn_app_t app_crypto;
static const akn_app_t *const k_apps[] = {&app_crypto};

#define X AKN_THEME_TEXT_X
#define LINE_Y(i) (int16_t)(AKN_THEME_STATUSBAR_H + 4 + (i) * 12)

void setUp(void)
{}
void tearDown(void)
{}

static void press(akn_key_t k)
{
    ui_port_short(k);
    akn_ui_tick();
}

static void test_crypto_on_a_240_panel(void)
{
    hal_host_set_now_us(0);
    ui_port_crypto_reset();
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    akn_ui_tick();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("crypto"));
    akn_ui_tick();
    ui_port_narrow_assert_inside("crypto_menu", true);
    ui_port_narrow_assert_text("crypto_menu", &gfx_font_mono16, X,
                               (int16_t)(AKN_THEME_STATUSBAR_H + AKN_THEME_ROW_TEXT_Y),
                               "SHA-256", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);

    /* Editor: title and controls whole. */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("crypto_editor", true);
    ui_port_narrow_assert_text("crypto_editor", &gfx_font_mono16, X, (int16_t)(16 + 4),
                               "SHA-256", AKN_THEME_ACCENT, AKN_THEME_BG);

    /* SHA-256 result: 64 hex chars wrap at 37 cells into two whole lines. */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("crypto_sha256", true);
    ui_port_narrow_assert_text("crypto_sha256", &gfx_font_mono10, X, LINE_Y(0), "Input: abc",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("crypto_sha256", &gfx_font_mono10, X, LINE_Y(1), "SHA-256:",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("crypto_sha256", &gfx_font_mono10, X, LINE_Y(2),
                               "ba7816bf8f01cfea414140de5dae2223b0036", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("crypto_sha256", &gfx_font_mono10, X, LINE_Y(3),
                               "1a396177a9cb410ff61f20015ad", AKN_THEME_FG, AKN_THEME_BG);

    /* Random bytes: one 32-char hex line fits. */
    press(AKN_KEY_BACK); /* menu */
    press(AKN_KEY_UP);   /* wrap to Random bytes (row 7) */
    press(AKN_KEY_OK);   /* run */
    ui_port_narrow_assert_inside("crypto_random", true);
    ui_port_narrow_assert_text("crypto_random", &gfx_font_mono10, X, LINE_Y(0),
                               "Random bytes (platform RNG):", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("crypto_random", &gfx_font_mono10, X, LINE_Y(1),
                               "000102030405060708090A0B0C0D0E0F", AKN_THEME_FG, AKN_THEME_BG);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crypto_on_a_240_panel);
    return UNITY_END();
}
