/*
 * test_ui_ir.c — the real IR app on the host UI test port (TASKS.md
 * AKN-0015): learn/decode/raw timing detail, learn timeout and cancel,
 * hardware-absent notices, the `.ir` profile manager (list/save-as/rename/
 * delete, name and conflict errors, storage BUSY/exported), and replay with
 * confirmation, TX guard refusals, stop path and on-screen/logged result.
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
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_ir.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_ir;
static const akn_app_t *const k_apps[] = {&app_ir};

void setUp(void)
{
    ui_port_ir_reset();
    ui_port_worker_inline(false);
    ui_port_storage_clear_files();
}

void tearDown(void)
{
    ui_port_ir_hold_tx(false);
    ui_port_worker_inline(false);
}

static void frame(void)
{
    akn_ui_tick();
}

/* A press plus enough ticks for worker notifications and a reload. */
static void press(akn_key_t k)
{
    ui_port_short(k);
    frame();
    frame();
    frame();
}

static void tick_at_ms(uint32_t ms)
{
    hal_host_set_now_us((uint64_t)ms * 1000u);
    const akn_event_t e = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&e));
    frame();
}

static void capture(ir_protocol_t p, uint16_t a, uint16_t c)
{
    ir_signal_t s = {.frame = {.protocol = p, .address = a, .command = c}};
    TEST_ASSERT_EQUAL(AKN_OK, ir_encode(&s.frame, &s.timings, &s.carrier_hz));
    ui_port_ir_receive(&s);
    frame();
}

static void raw_capture(void)
{
    ir_signal_t raw = {.carrier_hz = 38000,
                       .timings = {.n = 5, .us = {3000, 700, 900, 700, 900}}};
    ui_port_ir_receive(&raw);
    frame();
}

static void put_signal(const char *name, ir_protocol_t p, uint16_t a, uint16_t c)
{
    static char text[IR_RAW_TEXT_MAX];
    ir_signal_t s = {.frame = {.protocol = p, .address = a, .command = c}};
    TEST_ASSERT_EQUAL(AKN_OK, ir_encode(&s.frame, &s.timings, &s.carrier_hz));
    size_t n = ir_raw_format(&s, text, sizeof text - 1);
    TEST_ASSERT_NOT_EQUAL(0, n);
    text[n] = '\0';
    ui_port_storage_add_file(name, text);
}

static void boot(void)
{
    static bool inited;
    hal_host_set_now_us(0);
    if (!inited) {
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        inited = true;
    }
    ui_port_reset_records();
    akn_app_set_caps(AKN_CAP_IR_TX | AKN_CAP_IR_RX);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("ir"));
    frame();
}

/* From the learn view's first row (Learn) to row `row` (actions 0..3, or
 * the first capture at 6 with both halves present). */
static void view_move(size_t downs)
{
    for (size_t i = 0; i < downs; i++) {
        press(AKN_KEY_DOWN);
    }
}

static void test_ir_learn_detail_and_timeout(void)
{
    boot();
    TEST_ASSERT_TRUE(ui_port_ir_rx_on()); /* learn starts with the app */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: learn start"));

    /* Save last with nothing captured: row 0 Learn, row 1 Save last */
    view_move(1);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save refused: nothing captured"));

    capture(IR_PROTO_NEC, 0x00, 0x12);
    capture(IR_PROTO_RC5, 0x05, 0x35);
    capture(IR_PROTO_SIRC20, 0x1A5, 0x33);
    raw_capture();
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: view NEC 00/12"));
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: view unknown (raw)"));
    size_t n = 0;
    const ui_menu_item_t *vi = irview_items(&n);
    TEST_ASSERT_EQUAL_UINT(6 + IRAPP_RECENT, n);
    TEST_ASSERT_EQUAL_STRING("Stop learn", vi[0].label); /* visible stop while listening */
    TEST_ASSERT_EQUAL_STRING("Save last", vi[1].label);
    TEST_ASSERT_EQUAL_STRING("Save as...", vi[2].label);
    TEST_ASSERT_EQUAL_STRING("Browse saved", vi[3].label);
    TEST_ASSERT_EQUAL_STRING("IR HW optional", vi[4].label);
    TEST_ASSERT_EQUAL_STRING("Flying Fish not IR RX", vi[5].label);
    TEST_ASSERT_EQUAL_STRING("unknown (raw)", vi[6].label);
    TEST_ASSERT_EQUAL_STRING("SIRC20 1A5/33", vi[7].label);
    TEST_ASSERT_EQUAL_STRING("RC5 05/35", vi[8].label);
    TEST_ASSERT_EQUAL_STRING("NEC 00/12", vi[9].label);
    TEST_ASSERT_EQUAL_STRING("38k n5", irview_value(6));
    TEST_ASSERT_EQUAL_STRING("listening", irview_value(0));

    /* Selection is on Save last (row 1): 3 downs to the newest capture
     * (disabled notices are skipped) and OK opens the detail view. */
    view_move(3);
    press(AKN_KEY_OK);
    size_t dn = 0;
    const ui_menu_item_t *di = irdetail_items(&dn);
    TEST_ASSERT_EQUAL_UINT(9 + 5, dn);
    TEST_ASSERT_EQUAL_STRING("Send", di[0].label);
    TEST_ASSERT_EQUAL_STRING("Save", di[1].label);
    TEST_ASSERT_EQUAL_STRING("Save as...", di[2].label);
    TEST_ASSERT_EQUAL_STRING("Protocol", di[3].label);
    TEST_ASSERT_EQUAL_STRING("unknown (raw)", irdetail_value(3));
    TEST_ASSERT_EQUAL_STRING("-", irdetail_value(4));
    TEST_ASSERT_EQUAL_STRING("-", irdetail_value(5));
    TEST_ASSERT_EQUAL_STRING("38000 Hz", irdetail_value(6));
    TEST_ASSERT_EQUAL_STRING("5", irdetail_value(7));
    TEST_ASSERT_EQUAL_STRING("Raw timings", di[8].label);
    TEST_ASSERT_EQUAL_STRING("mark 3000", di[9].label);
    TEST_ASSERT_EQUAL_STRING("space 700", di[10].label);
    TEST_ASSERT_EQUAL_STRING("mark 900", di[11].label);
    /* The raw timing rows are selectable so UP/DOWN scrolls through them. */
    TEST_ASSERT_FALSE(di[9].disabled);
    for (int i = 0; i < 10; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_BACK); /* detail -> view, selection back at Learn */
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());

    /* Learn cancel / restart / timeout cleanup */
    press(AKN_KEY_OK); /* Learn: listening -> cancel */
    TEST_ASSERT_FALSE(ui_port_ir_rx_on());
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: learn cancelled"));
    TEST_ASSERT_EQUAL_STRING("idle", irview_value(0));
    press(AKN_KEY_OK); /* Learn: start again */
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());
    tick_at_ms(10000); /* 10 s: still listening */
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());
    ui_port_ir_receive(&(ir_signal_t){.carrier_hz = 38000,
                                      .timings = {.n = 3, .us = {3000, 700, 900}}});
    frame(); /* a capture resets the 15 s deadline (now + 15 s from 10 s) */
    tick_at_ms(20000);
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());
    tick_at_ms(26000);
    TEST_ASSERT_FALSE(ui_port_ir_rx_on());
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: learn timeout"));
    TEST_ASSERT_EQUAL_STRING("timeout", irview_value(0));
    press(AKN_KEY_OK); /* Learn: restart after timeout */
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());

    /* Saving with no card, then mounted with no worker */
    ui_port_storage_set(AKN_STORAGE_ABSENT, 0, 0);
    frame();
    view_move(1); /* selection is on Learn after the restart */
    press(AKN_KEY_OK); /* Save last -> refused before the worker */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save refused: no card"));
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    frame();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save refused: Not supported"));
    view_move(2); /* Save as... -> Browse saved */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse: Not supported"));
    press(AKN_KEY_BACK); /* empty browse -> view */
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());
    press(AKN_KEY_BACK); /* view -> launcher: app stop turns RX off */
    TEST_ASSERT_FALSE(ui_port_ir_rx_on());
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop ir"));
}

static void test_ir_hardware_absent(void)
{
    ui_port_ir_set_available(false, false);
    boot();
    TEST_ASSERT_FALSE(ui_port_ir_rx_on());
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: learn refused: IR receiver not detected"));
    TEST_ASSERT_EQUAL_STRING("no receiver", irview_value(0));
    size_t n = 0;
    const ui_menu_item_t *vi = irview_items(&n);
    TEST_ASSERT_EQUAL_UINT(4 + 2 + 2 + IRAPP_RECENT, n);
    TEST_ASSERT_EQUAL_STRING("IR receiver not detected", vi[4].label);
    TEST_ASSERT_EQUAL_STRING("IR transmitter not detected", vi[5].label);
    TEST_ASSERT_TRUE(vi[4].disabled);
    TEST_ASSERT_TRUE(vi[5].disabled);
    TEST_ASSERT_EQUAL_STRING("IR HW optional", vi[6].label);
    TEST_ASSERT_EQUAL_STRING("Flying Fish not IR RX", vi[7].label);
    press(AKN_KEY_OK); /* Learn: refuses again, no crash */
    TEST_ASSERT_FALSE(ui_port_ir_rx_on());
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: learn refused: IR receiver not detected"));

    /* A capture is never taken while the receiver is absent. */
    ui_port_ir_receive(&(ir_signal_t){.carrier_hz = 38000,
                                      .timings = {.n = 3, .us = {3000, 700, 900}}});
    frame();
    TEST_ASSERT_EQUAL_STRING("", vi[8].label);
    TEST_ASSERT_TRUE(vi[8].disabled);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop ir"));
}

static void test_ir_transmitter_absent(void)
{
    ui_port_ir_set_available(true, false);
    boot();
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());
    size_t n = 0;
    const ui_menu_item_t *vi = irview_items(&n);
    TEST_ASSERT_EQUAL_UINT(4 + 1 + 2 + IRAPP_RECENT, n);
    TEST_ASSERT_EQUAL_STRING("IR transmitter not detected", vi[4].label);
    capture(IR_PROTO_NEC, 0x10, 0x12);
    /* Learn row 0 -> Save last, Save as, Browse, then the newest capture. */
    view_move(4);
    press(AKN_KEY_OK); /* detail */
    size_t dn = 0;
    const ui_menu_item_t *di = irdetail_items(&dn);
    TEST_ASSERT_TRUE(di[0].disabled); /* Send is unavailable */
    TEST_ASSERT_EQUAL_STRING("NEC", irdetail_value(3));
    TEST_ASSERT_EQUAL_STRING("0x0010", irdetail_value(4));
    TEST_ASSERT_EQUAL_STRING("0x0012", irdetail_value(5));
    TEST_ASSERT_EQUAL_STRING("38000 Hz", irdetail_value(6));
    TEST_ASSERT_EQUAL_STRING("67", irdetail_value(7));

    ir_signal_t s = {.frame = {.protocol = IR_PROTO_NEC, .address = 0x10, .command = 0x12}};
    TEST_ASSERT_EQUAL(AKN_OK, ir_encode(&s.frame, &s.timings, &s.carrier_hz));
    ui_port_reset_records();
    irsend_confirm_signal("capture", &s);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: send refused: IR transmitter not detected"));
    TEST_ASSERT_EQUAL_STRING("no transmitter", irsend_status());
    TEST_ASSERT_FALSE(ui_port_log_contains("dialog: open"));
    TEST_ASSERT_EQUAL(0, ui_port_ir_tx_count());
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop ir"));
}

static void test_ir_browse_send_and_stop(void)
{
    ui_port_worker_inline(true);
    put_signal("lab_nec.ir", IR_PROTO_NEC, 0x00, 0x12);
    ui_port_storage_add_file("lab_raw.ir", "akn-ir 1\ncarrier 38000\n"
                                           "timings 3000 700 900 700 900\n");
    ui_port_storage_add_file("lab_bad.ir", "akn-ir 1\ncarrier 38000\ntimings 9000 0 560\n");
    ui_port_storage_add_file("notes.txt", "not a signal\n");
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    boot();
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());

    view_move(3); /* Browse saved */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse 3 files")); /* notes.txt skipped */
    size_t n = 0;
    const irbrowse_entry_t *e = irbrowse_entries(&n);
    TEST_ASSERT_EQUAL(3, n);
    TEST_ASSERT_EQUAL_STRING("lab_bad.ir", e[0].name);
    TEST_ASSERT_FALSE(e[0].valid);
    TEST_ASSERT_EQUAL_STRING("(invalid)", e[0].what);
    TEST_ASSERT_EQUAL_STRING("lab_nec.ir", e[1].name);
    TEST_ASSERT_EQUAL_STRING("NEC 00/12", e[1].what);
    TEST_ASSERT_EQUAL_STRING("unknown (raw)", e[2].what);
    size_t bn = 0;
    const ui_menu_item_t *bi = irbrowse_items(&bn);
    TEST_ASSERT_EQUAL_UINT(4, bn);
    TEST_ASSERT_EQUAL_STRING("Status", bi[0].label);
    TEST_ASSERT_TRUE(bi[0].disabled);
    TEST_ASSERT_TRUE(bi[1].disabled); /* lab_bad.ir invalid */
    TEST_ASSERT_EQUAL_STRING("lab_nec.ir", bi[2].label);
    TEST_ASSERT_EQUAL_STRING("unknown (raw)", irbrowse_value(3));

    irbrowse_activate(0); /* status row: never selectable; refused anyway */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: send refused: invalid file"));
    irbrowse_activate(1); /* lab_bad.ir */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: send refused: invalid file"));

    /* The selection starts on the first valid file: lab_nec.ir */
    press(AKN_KEY_OK); /* opens the action screen */
    size_t fn = 0;
    const ui_menu_item_t *fi = irbrowse_file_items(&fn);
    TEST_ASSERT_EQUAL_UINT(6, fn);
    TEST_ASSERT_EQUAL_STRING("Send", fi[0].label);
    TEST_ASSERT_EQUAL_STRING("Stop TX", fi[1].label);
    TEST_ASSERT_TRUE(fi[1].disabled);
    TEST_ASSERT_EQUAL_STRING("Rename", fi[2].label);
    TEST_ASSERT_EQUAL_STRING("Delete", fi[3].label);
    TEST_ASSERT_EQUAL_STRING("TX status", fi[4].label);
    TEST_ASSERT_EQUAL_STRING("NEC 00/12", irbrowse_file_value(5));
    TEST_ASSERT_EQUAL_STRING("idle", irbrowse_file_value(4));

    press(AKN_KEY_OK); /* Send: loads, confirms */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "irapp: confirm lab_nec.ir: NEC 00/12, 38000 Hz, 67 pulses, 68 ms. Own devices only."));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Transmit IR?\""));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: send cancelled"));
    TEST_ASSERT_EQUAL(0, ui_port_ir_tx_count()); /* nothing without OK */

    press(AKN_KEY_OK); /* Send again */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_EQUAL(1, ui_port_ir_tx_count());
    TEST_ASSERT_EQUAL(IR_PROTO_NEC, ui_port_ir_last_tx()->frame.protocol);
    TEST_ASSERT_EQUAL_HEX16(0x12, ui_port_ir_last_tx()->frame.command);
    TEST_ASSERT_EQUAL(38000, ui_port_ir_last_tx()->carrier_hz);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: sent lab_nec.ir"));
    TEST_ASSERT_EQUAL_STRING("sent", irbrowse_file_value(4));

    ui_port_ir_fail_next_tx(AKN_ERR_BUSY); /* inside the guard's interval */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: send refused: busy"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Wait a moment\""));
    TEST_ASSERT_EQUAL_STRING("busy", irbrowse_file_value(4));
    press(AKN_KEY_OK); /* dismiss */

    ui_port_ir_fail_next_tx(AKN_ERR_INVALID_ARG);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: send refused: Invalid argument"));
    TEST_ASSERT_EQUAL(1, ui_port_ir_tx_count());

    /* the file vanishes between listing and loading */
    ui_port_storage_clear_files();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: send refused: cannot read lab_nec.ir"));

    /* Stop path: a held transmission is aborted from the action screen */
    put_signal("lab_nec.ir", IR_PROTO_NEC, 0x00, 0x12);
    ui_port_ir_hold_tx(true);
    press(AKN_KEY_OK); /* Send */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_ir_tx_pending());
    TEST_ASSERT_EQUAL_STRING("sending", irbrowse_file_value(4));
    press(AKN_KEY_DOWN); /* Stop TX */
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL(1, ui_port_ir_stop_count());
    TEST_ASSERT_FALSE(ui_port_ir_tx_pending());
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: stop requested lab_nec.ir"));
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: send stopped: lab_nec.ir"));
    TEST_ASSERT_EQUAL_STRING("stopped", irbrowse_file_value(4));
    ui_port_ir_hold_tx(false);
    TEST_ASSERT_EQUAL(2, ui_port_ir_tx_count());

    /* BACK: list, then view, then launcher */
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());
    put_signal("lab_nec.ir", IR_PROTO_NEC, 0x00, 0x12);
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    frame();
    press(AKN_KEY_BACK); /* list -> view */
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());

    /* card goes while the list is open: it empties */
    view_move(3);
    press(AKN_KEY_OK); /* Browse saved */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse 1 files"));
    ui_port_storage_set(AKN_STORAGE_ABSENT, 0, 0);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse: card gone"));
    (void)irbrowse_entries(&n);
    TEST_ASSERT_EQUAL(0, n);
    TEST_ASSERT_EQUAL_STRING("no card", irbrowse_status());

    /* no card: an empty list, said so */
    press(AKN_KEY_BACK); /* browse -> view */
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());
    view_move(3);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse: no card"));
    (void)irbrowse_entries(&n);
    TEST_ASSERT_EQUAL(0, n);

    press(AKN_KEY_BACK); /* browse -> view */
    TEST_ASSERT_TRUE(ui_port_ir_rx_on());
    press(AKN_KEY_BACK); /* view -> launcher */
    TEST_ASSERT_FALSE(ui_port_ir_rx_on());
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop ir"));
}

static void test_ir_profiles(void)
{
    ui_port_worker_inline(true);
    put_signal("a.ir", IR_PROTO_NEC, 0x01, 0x02);
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    boot();

    capture(IR_PROTO_RC5, 0x05, 0x35);
    /* Learn 0 -> Save last 1 -> Save as... 2 */
    view_move(2);
    press(AKN_KEY_OK); /* opens the name editor */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save-as prompt"));
    /* empty name rejected, editor stays open */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: name rejected: empty"));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: edit cancelled"));
    TEST_ASSERT_NULL(ui_port_storage_file("b.ir"));

    /* Save as "b": UP/DOWN appends 'a', then DOWN increments to 'b' */
    press(AKN_KEY_OK); /* reopen editor */
    press(AKN_KEY_DOWN); /* append 'a' */
    press(AKN_KEY_DOWN); /* 'a' -> 'b' */
    press(AKN_KEY_OK);   /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: saved b.ir"));
    const char *text = ui_port_storage_file("b.ir");
    TEST_ASSERT_NOT_NULL(text);
    ir_signal_t back;
    TEST_ASSERT_EQUAL(AKN_OK, ir_raw_parse(text, strlen(text), &back));
    TEST_ASSERT_EQUAL_INT(IR_PROTO_RC5, back.frame.protocol);
    TEST_ASSERT_EQUAL_HEX16(0x05, back.frame.address);
    TEST_ASSERT_EQUAL_HEX16(0x35, back.frame.command);

    /* conflict: saving b again is refused, case-insensitively */
    press(AKN_KEY_OK);   /* Save as... still selected */
    press(AKN_KEY_DOWN); /* 'a' */
    press(AKN_KEY_DOWN); /* 'b' */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save failed: name exists"));
    ir_signal_t sig = {.frame = {.protocol = IR_PROTO_NEC, .address = 1, .command = 2}};
    TEST_ASSERT_EQUAL(AKN_OK, ir_encode(&sig.frame, &sig.timings, &sig.carrier_hz));
    ui_port_reset_records();
    irbrowse_save_as(&sig, "bad/char");
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save refused: invalid name (bad char)"));
    irbrowse_save_as(&sig, ".hidden");
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save refused: invalid name (starts with .)"));
    char longbase[IR_PROFILE_BASE_MAX + 3];
    memset(longbase, 'x', sizeof longbase - 1);
    longbase[sizeof longbase - 1] = '\0';
    irbrowse_save_as(&sig, longbase);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save refused: invalid name (too long)"));

    /* Browse: a.ir, b.ir */
    view_move(1); /* from Save as... to Browse saved */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse 2 files"));
    size_t n = 0;
    const irbrowse_entry_t *e = irbrowse_entries(&n);
    TEST_ASSERT_EQUAL(2, n);
    TEST_ASSERT_EQUAL_STRING("a.ir", e[0].name);
    TEST_ASSERT_EQUAL_STRING("b.ir", e[1].name);

    /* Select b.ir (selection starts on a.ir), open its actions */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    const irbrowse_entry_t *sel = irbrowse_selected();
    TEST_ASSERT_NOT_NULL(sel);
    TEST_ASSERT_EQUAL_STRING("b.ir", sel->name);
    /* Rename b -> c: file actions 0 Send, 1 Stop TX, 2 Rename */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: rename prompt"));
    press(AKN_KEY_LEFT);
    press(AKN_KEY_DOWN); /* b -> c */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: renamed b.ir -> c.ir"));
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse 2 files"));
    TEST_ASSERT_NULL(ui_port_storage_file("b.ir"));
    TEST_ASSERT_NOT_NULL(ui_port_storage_file("c.ir"));

    /* Select c.ir (a.ir sorts first) and try to rename it onto a.ir */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* actions */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* Rename */
    press(AKN_KEY_LEFT);
    press(AKN_KEY_UP); /* c -> b */
    press(AKN_KEY_UP); /* b -> a */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: rename failed: name exists"));
    TEST_ASSERT_NOT_NULL(ui_port_storage_file("c.ir"));
    TEST_ASSERT_NOT_NULL(ui_port_storage_file("a.ir"));

    /* Same name is refused before the worker */
    press(AKN_KEY_OK); /* Rename again (still on the action screen, selection Reset? see below) */
    /* After the failed rename the editor closed back to the file screen with
     * the selection still on Rename. */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: rename prompt"));
    press(AKN_KEY_OK); /* unchanged "c" */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: rename refused: same name"));

    /* Delete c.ir: DOWN moves from Rename to Delete */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Delete profile?\""));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: delete cancelled"));
    TEST_ASSERT_NOT_NULL(ui_port_storage_file("c.ir"));
    press(AKN_KEY_OK); /* Delete again */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: deleted c.ir"));
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse 1 files"));
    TEST_ASSERT_NULL(ui_port_storage_file("c.ir"));
    e = irbrowse_entries(&n);
    TEST_ASSERT_EQUAL(1, n);
    TEST_ASSERT_EQUAL_STRING("a.ir", e[0].name);

    /* Storage exported over USB: clear error on screen and in logs */
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 1u << 20, 1u << 20);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: browse: storage busy: exported over USB"));
    TEST_ASSERT_EQUAL_STRING("busy: exported", irbrowse_status());
    (void)irbrowse_entries(&n);
    TEST_ASSERT_EQUAL(0, n);
    irbrowse_save_as(&sig, "newone");
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save refused: storage busy: exported over USB"));
    irbrowse_rename("a.ir", "z");
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: rename refused: storage busy: exported over USB"));
    irbrowse_delete("a.ir");
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: delete refused: storage busy: exported over USB"));
    TEST_ASSERT_NOT_NULL(ui_port_storage_file("a.ir")); /* untouched */

    press(AKN_KEY_BACK); /* browse -> view */
    press(AKN_KEY_BACK); /* app stops */
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop ir"));
}

/* Storage mounted again for the exported operation refuses: the fake reports
 * BUSY from the worker itself while the state still says mounted. */
static void test_ir_profile_busy_from_storage(void)
{
    ui_port_worker_inline(true);
    ui_port_storage_clear_files();
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    boot();
    capture(IR_PROTO_NEC, 0x01, 0x02);

    /* A worker already running holds the shared buffers: refused as busy. */
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 0, 0);
    frame();
    ir_signal_t sig = {.frame = {.protocol = IR_PROTO_NEC, .address = 1, .command = 2}};
    TEST_ASSERT_EQUAL(AKN_OK, ir_encode(&sig.frame, &sig.timings, &sig.carrier_hz));
    irbrowse_save_as(&sig, "x");
    TEST_ASSERT_TRUE(ui_port_log_contains("irapp: save refused: storage busy: exported over USB"));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop ir"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_ir_learn_detail_and_timeout);
    RUN_TEST(test_ir_hardware_absent);
    RUN_TEST(test_ir_transmitter_absent);
    RUN_TEST(test_ir_browse_send_and_stop);
    RUN_TEST(test_ir_profiles);
    RUN_TEST(test_ir_profile_busy_from_storage);
    return UNITY_END();
}
