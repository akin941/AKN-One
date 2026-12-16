/*
 * test_ui_narrow_subghz.c — the Sub-GHz app on a 240x240 panel (TASKS.md STARK-1602), on the
 * fakes of test_ui_subghz.c: home and the analysis of a capture. A long decode is listed 12 hex
 * digits a row instead of 16, so every digit stays on a 27-cell row; the list scrolls as on
 * 320x240.
 */
#include <stdio.h>
#include <string.h>
#include "fake_subghz_decode_vectors.h"
#include "stark_app.h"
#include "stark_caps.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_hal_host_control.h"
#include "stark_input.h"
#include "stark_storage.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "ui_port_subghz.h"
#include "unity.h"

extern const stark_app_t app_subghz;
static const stark_app_t *const k_apps[] = {&app_subghz};
static bool s_ui_ready;

#define X STARK_THEME_TEXT_X

void setUp(void)
{
    hal_host_set_now_us(0);
    ui_port_subghz_reset();
    if (!s_ui_ready) {
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(STARK_OK, stark_event_init());
        TEST_ASSERT_EQUAL(STARK_OK, stark_display_init());
        TEST_ASSERT_EQUAL(STARK_OK, stark_ui_init());
        TEST_ASSERT_EQUAL(STARK_OK, stark_app_init(k_apps, 1));
        stark_app_set_caps(STARK_CAP_SUBGHZ);
        s_ui_ready = true;
    }
    ui_port_subghz_set_ready(true);
    ui_port_worker_inline(true);
    ui_port_storage_clear_files();
    ui_port_storage_set(STARK_STORAGE_MOUNTED, 1u << 20, 1u << 20);
}

void tearDown(void)
{
    (void)stark_ui_pop_to_root();
    ui_port_worker_inline(false);
}

static void press(stark_key_t k)
{
    ui_port_short(k);
    stark_ui_tick();
}

static void presses(stark_key_t k, int n)
{
    for (int i = 0; i < n; i++) {
        press(k);
    }
}

static void launch(void)
{
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_launch("subghz"));
    stark_ui_tick();
}

static const fake_dec_vector_t *dec_vector(const char *name)
{
    for (size_t i = 0; i < FAKE_DEC_VECTOR_COUNT; i++) {
        if (strcmp(k_fake_dec_vectors[i].name, name) == 0) {
            return &k_fake_dec_vectors[i];
        }
    }
    TEST_FAIL_MESSAGE(name);
    return NULL;
}

/* Home -> Capture -> Start, the symbols arrive, the capture ends, and Decode is opened. */
static void capture_to_analysis(const fake_dec_vector_t *v)
{
    presses(STARK_KEY_DOWN, 2);
    press(STARK_KEY_OK);
    stark_ui_tick();
    presses(STARK_KEY_DOWN, 2);
    press(STARK_KEY_OK);
    ui_port_subghz_capture_feed(v->sym, v->n);
    ui_port_subghz_capture_end();
    stark_ui_tick();
    presses(STARK_KEY_DOWN, 2);
    press(STARK_KEY_OK);
}

static void test_home(void)
{
    launch();
    ui_port_narrow_assert_inside("home", true);
    ui_port_narrow_assert_row("home", 0, X, "RSSI meter", "433.920 MHz", true, false);
    ui_port_narrow_assert_row("home", 3, X, "Saved", NULL, false, false);
}

static void test_a_128_bit_decode_keeps_every_digit(void)
{
    launch();
    capture_to_analysis(dec_vector("pwm128_750_78"));
    TEST_ASSERT_TRUE(ui_port_log_contains("hex=3e8be646f938ace22e21bfd8269a65b9"));
    ui_port_narrow_assert_inside("decode_128", true);
    ui_port_narrow_assert_row("decode_128", 0, X, "Bursts", "1/1", true, false);
    ui_port_narrow_assert_row("decode_128", 1, X, "PWM 128 bits", "x1", false, false);
    /* 16 digits and "747/1866 us" are 28 cells: twelve a row, all 32 on screen */
    ui_port_narrow_assert_row("decode_128", 2, X, "3e8be646f938", "747/1866 us", false, false);
    ui_port_narrow_assert_row("decode_128", 3, X, "ace22e21bfd8", NULL, false, false);
    ui_port_narrow_assert_row("decode_128", 4, X, "269a65b9", NULL, false, false);
}

static void test_ten_frames_scroll_nine_rows_at_a_time(void)
{
    launch();
    capture_to_analysis(dec_vector("ten_distinct_pwm"));
    TEST_ASSERT_TRUE(ui_port_log_contains("subghzapp: decode 10 bursts, 10 decoded, 0 unknown"));
    ui_port_narrow_assert_inside("decode_many", true);
    ui_port_narrow_assert_scrollbar("decode_many");
    ui_port_narrow_assert_row("decode_many", 0, X, "Bursts", "10/10", true, true);
    ui_port_narrow_assert_row("decode_many", 8, X, "016f", "400/1200 us", false, true);
    presses(STARK_KEY_DOWN, 9);
    ui_port_narrow_assert_inside("decode_many_end", true);
    ui_port_narrow_assert_row("decode_many_end", 7, X, "016f", "400/1200 us", false, true);
    ui_port_narrow_assert_row("decode_many_end", 8, X, "Not shown", "+6", true, true);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_home);
    RUN_TEST(test_a_128_bit_decode_keeps_every_digit);
    RUN_TEST(test_ten_frames_scroll_nine_rows_at_a_time);
    return UNITY_END();
}
