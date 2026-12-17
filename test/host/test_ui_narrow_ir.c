/*
 * test_ui_narrow_ir.c — the IR app on a 240x240 panel (TASKS.md AKN-0015,
 * AKN-1602), on the fakes of test_ui_ir.c: the learn view rows with the
 * protocol/address/command and raw labels, the hardware notes, and the
 * capture detail view with its scrollable raw timing list.
 */
#include <stdio.h>
#include <string.h>
#include "ir_codec.h"
#include "ir_raw.h"
#include "irapp.h"
#include "akn_app.h"
#include "akn_caps.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_ir.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_ir;
static const akn_app_t *const k_apps[] = {&app_ir};

#define X AKN_THEME_TEXT_X

void setUp(void)
{
    ui_port_ir_reset();
    ui_port_worker_inline(false);
    ui_port_storage_clear_files();
}
void tearDown(void)
{}

static void capture(ir_protocol_t p, uint16_t a, uint16_t c)
{
    ir_signal_t s = {.frame = {.protocol = p, .address = a, .command = c}};
    (void)ir_encode(&s.frame, &s.timings, &s.carrier_hz);
    ui_port_ir_receive(&s);
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    akn_ui_tick();
    akn_ui_tick();
}

static void info(const char *screen, size_t row, const char *label, const char *value,
                 bool scrollbar)
{
    ui_port_narrow_assert_row_in(screen, row, X, label, value, AKN_THEME_DISABLED, AKN_THEME_BG,
                                 scrollbar);
}

static void test_the_captures(void)
{
    hal_host_set_now_us(0);
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    akn_app_set_caps(AKN_CAP_IR_TX | AKN_CAP_IR_RX);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("ir"));
    akn_ui_tick();
    ui_port_narrow_assert_inside("empty", true);

    capture(IR_PROTO_NEC, 0x00, 0x12);
    capture(IR_PROTO_RC5, 0x05, 0x35);
    capture(IR_PROTO_SIRC20, 0x1A5, 0x33);
    ir_signal_t raw = {.carrier_hz = 38000, .timings = {.n = 5, .us = {3000, 700, 900, 700, 900}}};
    ui_port_ir_receive(&raw);
    akn_ui_tick();
    ui_port_narrow_assert_inside("captures", true);
    ui_port_narrow_assert_row("captures", 0, X, "Stop learn", "listening", true, true);
    ui_port_narrow_assert_row("captures", 1, X, "Save last", NULL, false, true);
    ui_port_narrow_assert_row("captures", 2, X, "Save as...", NULL, false, true);
    ui_port_narrow_assert_row("captures", 3, X, "Browse saved", NULL, false, true);
    info("captures", 4, "IR HW optional", NULL, true);
    info("captures", 5, "Flying Fish not IR RX", NULL, true);
    ui_port_narrow_assert_row("captures", 6, X, "unknown (raw)", "38k n5", false, true);
    ui_port_narrow_assert_row("captures", 7, X, "SIRC20 1A5/33", "40k n41", false, true);
    ui_port_narrow_assert_row("captures", 8, X, "RC5 05/35", "36k n19", false, true);
    ui_port_narrow_assert_scrollbar("captures");

    /* Learn (0) -> Save last (1) -> Save as (2) -> Browse (3) -> newest capture */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* detail of the raw capture */
    ui_port_narrow_assert_inside("detail", true);
    ui_port_narrow_assert_row("detail", 0, X, "Send", NULL, true, true);
    ui_port_narrow_assert_row("detail", 1, X, "Save", NULL, false, true);
    ui_port_narrow_assert_row("detail", 2, X, "Save as...", NULL, false, true);
    info("detail", 3, "Protocol", "unknown (raw)", true);
    info("detail", 4, "Address", "-", true);
    info("detail", 5, "Command", "-", true);
    info("detail", 6, "Carrier", "38000 Hz", true);
    info("detail", 7, "Durations", "5", true);
    ui_port_narrow_assert_row_in("detail", 8, X, "Raw timings", NULL, AKN_THEME_ACCENT,
                                 AKN_THEME_BG, true);
    /* scrolling down to the raw timings selects the first one (mark 3000) */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("detail", 8, X, "mark 3000", NULL, true, true);
    ui_port_narrow_assert_scrollbar("detail");
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop ir"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_captures);
    return UNITY_END();
}
