/*
 * test_ui_narrow_ir.c — the IR app on a 240x240 panel (TASKS.md STARK-1602), on the fakes of
 * test_ui_ir.c: the captures of four protocols and a raw signal, each decoded value whole.
 */
#include <stdio.h>
#include <string.h>
#include "ir_codec.h"
#include "ir_raw.h"
#include "irapp.h"
#include "stark_app.h"
#include "stark_caps.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_hal_host_control.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_port.h"
#include "ui_port_ir.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const stark_app_t app_ir;
static const stark_app_t *const k_apps[] = {&app_ir};

#define X STARK_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

static void capture(ir_protocol_t p, uint16_t a, uint16_t c)
{
    ir_signal_t s = {.frame = {.protocol = p, .address = a, .command = c}};
    (void)ir_encode(&s.frame, &s.timings, &s.carrier_hz);
    ui_port_ir_receive(&s);
    stark_ui_tick();
}

static void test_the_captures(void)
{
    hal_host_set_now_us(0);
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(STARK_OK, stark_event_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_display_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_ui_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_init(k_apps, 1));
    stark_app_set_caps(STARK_CAP_IR_TX | STARK_CAP_IR_RX);
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_launch("ir"));
    stark_ui_tick();
    ui_port_narrow_assert_inside("empty", true);
    capture(IR_PROTO_NEC, 0x00, 0x12);
    capture(IR_PROTO_RC5, 0x05, 0x35);
    capture(IR_PROTO_SIRC20, 0x1A5, 0x33);
    ir_signal_t raw = {.carrier_hz = 38000, .timings = {.n = 5, .us = {3000, 700, 900, 700, 900}}};
    ui_port_ir_receive(&raw);
    stark_ui_tick();
    ui_port_narrow_assert_inside("captures", true);
    ui_port_narrow_assert_row("captures", 0, X, "Save last", NULL, true, false);
    ui_port_narrow_assert_row("captures", 2, X, "RAW 5", "38k n5", false, false);
    ui_port_narrow_assert_row("captures", 3, X, "SIRC20 1A5/33", "40k n41", false, false);
    ui_port_narrow_assert_row("captures", 4, X, "RC5 05/35", "36k n19", false, false);
    ui_port_narrow_assert_row("captures", 5, X, "NEC 00/12", "38k n67", false, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_captures);
    return UNITY_END();
}
