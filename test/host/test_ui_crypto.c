/*
 * test_ui_crypto.c — the real Crypto app on the host UI test port (TASKS.md
 * AKN-0018 AC 3/5): tool list, input editor, SHA-256/SHA-512, legacy MD5,
 * Base64, HEX/ASCII and platform-RNG random bytes with a deterministic
 * host RNG port.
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
#include "unity.h"

extern const akn_app_t app_crypto;
static const akn_app_t *const k_apps[] = {&app_crypto};
static bool s_inited;

#define ROW_Y(i) (int16_t)(AKN_THEME_STATUSBAR_H + 4 + (i) * 12)

void setUp(void)
{}
void tearDown(void)
{
    (void)akn_ui_pop_to_root();
    akn_ui_tick();
}

static void frame(void)
{
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    frame();
}

static void begin(void)
{
    if (!s_inited) {
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        s_inited = true;
    }
    hal_host_set_now_us(0);
    ui_port_crypto_reset();
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("crypto"));
    frame();
}

static void assert_result_line(int i, const char *text, uint16_t fg)
{
    static uint16_t expect[UI_PORT_W * 12];
    for (size_t k = 0; k < sizeof expect / sizeof expect[0]; k++) {
        expect[k] = AKN_THEME_BG;
    }
    gfx_surface_t s;
    gfx_surface_init(&s, expect, UI_PORT_W, 10, 0, ROW_Y(i));
    (void)gfx_text(&s, &gfx_font_mono10, AKN_THEME_TEXT_X, ROW_Y(i), text, fg, AKN_THEME_BG,
                   true);
    for (int y = 0; y < 10; y++) {
        for (int x = 0; x < UI_PORT_W; x++) {
            if (expect[y * UI_PORT_W + x] != ui_port_pixel(x, ROW_Y(i) + y)) {
                char msg[96];
                snprintf(msg, sizeof msg, "line %d (\"%s\") differs at %d,%d", i, text, x,
                         ROW_Y(i) + y);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    }
}

static void run_and_return(void)
{
    press(AKN_KEY_OK);
}

static void test_crypto_tools(void)
{
    begin();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: start crypto"));

    /* SHA-256 on the default input "abc" (50-cell lines on 320 px). */
    run_and_return(); /* menu -> editor */
    run_and_return(); /* editor -> result */
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: sha256 len=3"));
    assert_result_line(0, "Input: abc", AKN_THEME_FG);
    assert_result_line(1, "SHA-256:", AKN_THEME_FG);
    assert_result_line(2,
                       "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb4", AKN_THEME_FG);
    assert_result_line(3, "10ff61f20015ad", AKN_THEME_FG);
    press(AKN_KEY_BACK); /* result -> menu */

    /* SHA-512 (row 1). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: sha512 len=3"));
    assert_result_line(1, "SHA-512:", AKN_THEME_FG);
    assert_result_line(2,
                       "ddaf35a193617abacc417349ae20413112e6fa4e89a97ea20a", AKN_THEME_FG);
    assert_result_line(3,
                       "9eeee64b55d39a2192992a274fc1a836ba3c23a3feebbd454d", AKN_THEME_FG);
    assert_result_line(4, "4423643ce80e2a9ac94fa54ca49f", AKN_THEME_FG);
    press(AKN_KEY_BACK);

    /* MD5 is labelled legacy (row 2). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: md5 len=3"));
    assert_result_line(1, "MD5 (legacy):", AKN_THEME_FG);
    assert_result_line(2, "900150983cd24fb0d6963f7d28e17f72", AKN_THEME_FG);
    assert_result_line(3, "legacy checksum, not security", AKN_THEME_FG);
    press(AKN_KEY_BACK);

    /* Base64 encode (row 3). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: b64enc len=5"));
    assert_result_line(1, "Base64:", AKN_THEME_FG);
    assert_result_line(2, "aGVsbG8=", AKN_THEME_FG);
    press(AKN_KEY_BACK);

    /* Base64 decode (row 4). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: b64dec len=8"));
    assert_result_line(1, "Decoded: hello", AKN_THEME_FG);
    assert_result_line(2, "Bytes: 5", AKN_THEME_FG);
    press(AKN_KEY_BACK);

    /* HEX encode (row 5). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: hexenc len=2"));
    assert_result_line(1, "HEX: 6869", AKN_THEME_FG);
    press(AKN_KEY_BACK);

    /* HEX decode (row 6). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: hexdec len=4"));
    assert_result_line(1, "ASCII: hi", AKN_THEME_FG);
    assert_result_line(2, "Bytes: 2", AKN_THEME_FG);
    press(AKN_KEY_BACK);

    /* Random bytes (row 7) run with the platform RNG port immediately. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: random bytes=16"));
    TEST_ASSERT_EQUAL_size_t(1, ui_port_crypto_calls());
    assert_result_line(0, "Random bytes (platform RNG):", AKN_THEME_FG);
    assert_result_line(1, "000102030405060708090A0B0C0D0E0F", AKN_THEME_FG);
    assert_result_line(2, "Bytes: 16", AKN_THEME_FG);
    press(AKN_KEY_BACK);

    /* Edit the input: "abc" -> "abcd" (DOWN appends 'a', three more steps to 'd'). */
    press(AKN_KEY_DOWN); /* menu is at row 7; DOWN wraps to row 0 (SHA-256) */
    press(AKN_KEY_OK);   /* editor */
    press(AKN_KEY_RIGHT);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* run */
    TEST_ASSERT_TRUE(ui_port_log_contains("crypto: sha256 len=4"));
    assert_result_line(0, "Input: abcd", AKN_THEME_FG);
    assert_result_line(2,
                       "88d4266fd4e6338d13b845fcf289579d209c897823b9217da3", AKN_THEME_FG);
    assert_result_line(3, "e161936f031589", AKN_THEME_FG);
    press(AKN_KEY_BACK); /* result -> menu */
    press(AKN_KEY_BACK); /* leave app */
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop crypto"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crypto_tools);
    return UNITY_END();
}
