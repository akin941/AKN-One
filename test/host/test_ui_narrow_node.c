/*
 * test_ui_narrow_node.c — the Node: Link app on the 240x240 panel (TASKS.md
 * AKN-0030, ADR-0077; BLE AKN-0031): warning, home/node list, discovering,
 * command menu, Ping/Status results, scan AP list, deauth setup/editor/confirm,
 * beacon setup/confirm/running/result, BLE scan list/detail (parsed fields),
 * BLE adv setup/confirm/running/stop/result, every screen drawn whole inside
 * the panel.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_input.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_node_link.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const akn_app_t app_node;
static const akn_app_t *const k_apps[] = {&app_node};
static bool s_inited;

#define X AKN_THEME_TEXT_X
#define MONO10 (&gfx_font_mono10)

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
    frame();
}

static void publish_tick(uint64_t now_us)
{
    hal_host_set_now_us(now_us);
    const akn_event_t e = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&e));
    frame();
}

static void begin(void)
{
    if (!s_inited) {
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        s_inited = true;
    }
    hal_host_set_now_us(0);
    ui_port_node_link_reset();
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("node"));
    frame();
}

static void assert_line(const char *screen, int16_t y, const char *text, uint16_t fg, uint16_t bg)
{
    ui_port_narrow_assert_text(screen, MONO10, X, y, text, fg, bg);
}

static void test_narrow_node_screens(void)
{
    begin();
    ui_port_narrow_assert_inside("warn", true);
    assert_line("warn", 20, "ESP-NOW helper node link", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("warn", 34, "authorised lab only", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("warn", 48, "ESP-NOW is unencrypted", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("warn", 104, "OK: accept  BACK: exit", AKN_THEME_ACCENT, AKN_THEME_BG);

    press(AKN_KEY_OK); /* open */
    ui_port_narrow_assert_inside("home_empty", true);
    assert_line("home_empty", 20, "Node Link", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("home_empty", 34, "Discover nodes", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("home_empty", 50, "No nodes yet", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("home_empty", 228, "OK select  BACK exit", AKN_THEME_FG, AKN_THEME_BG);

    press(AKN_KEY_OK); /* discover */
    ui_port_narrow_assert_inside("discovering", true);
    assert_line("discovering", 20, "Discovering nodes", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("discovering", 34, "window 3000 ms", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("discovering", 46, "found 0", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("discovering", 58, "broadcast PING", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(1000000u);
    publish_tick(2000000u);
    publish_tick(3000000u);

    ui_port_narrow_assert_inside("home_node", true);
    assert_line("home_node", 34, "Discover nodes", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("home_node", 48, "N1 02:41:4b:4e:00:01 up12s", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_DOWN);
    assert_line("home_selected", 48, "N1 02:41:4b:4e:00:01 up12s", AKN_THEME_SEL_FG,
                AKN_THEME_SEL_BG);
    press(AKN_KEY_OK); /* command menu */

    ui_port_narrow_assert_inside("cmd", true);
    assert_line("cmd", 20, "Node 1  up12s", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("cmd", 34, "Ping", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("cmd", 48, "Status", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd", 62, "Scan APs", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd", 76, "Deauth", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd", 90, "Beacon spam", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd", 104, "BLE scan", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd", 118, "BLE adv spam", AKN_THEME_FG, AKN_THEME_BG);

    /* Ping running and result. */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("ping_run", true);
    assert_line("ping_run", 20, "Ping node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ping_run", 34, "waiting for PONG...", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ping_run", 228, "OK/BACK: stop", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(3100000u);
    ui_port_narrow_assert_inside("ping_res", true);
    assert_line("ping_res", 20, "PONG node 1", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("ping_res", 32, "uptime 12 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ping_res", 44, "OK/BACK: menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK);

    /* Status result. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    publish_tick(3200000u);
    ui_port_narrow_assert_inside("status_res", true);
    assert_line("status_res", 20, "STATUS node 1", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("status_res", 32, "uptime 345 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("status_res", 44, "channel 1", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("status_res", 56, "tx ok 42 err 3", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("status_res", 68, "last error none", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK);

    /* Scan AP list. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    publish_tick(3300000u);
    ui_port_narrow_assert_inside("scan", true);
    assert_line("scan", 20, "APs 3  chunks 2", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("scan", 34, "LabNet", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("scan", 46, "ch=6 rssi=-48 00:11:22:33:44:55", AKN_THEME_SEL_FG,
                AKN_THEME_SEL_BG);
    assert_line("scan", 60, "OpenLab", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("scan", 72, "ch=11 rssi=-70 00:11:22:33:44:66", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("scan", 86, "AKN-Test", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("scan", 98, "ch=1 rssi=-55 02:41:4b:4e:00:09", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("scan", 228, "OK/BACK menu  U/D scroll", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK);

    /* Deauth setup, editor and confirm dialog. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("deauth", true);
    assert_line("deauth", 20, "Deauth node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("deauth", 34, "Target: broadcast", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("deauth", 48, "BSSID: 00:11:22:33:44:55", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("deauth", 62, "Client: (broadcast)", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("deauth", 76, "Channel: 6", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("deauth", 90, "Duration: 500 ms", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("deauth", 104, "Start deauth", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* BSSID editor */
    ui_port_narrow_assert_inside("editor", true);
    assert_line("editor", 20, "BSSID hex", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("editor", 50, "len 17/17", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK);
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* confirm dialog */
    ui_port_narrow_assert_inside("deauth_dialog", false);
    ui_port_narrow_assert_dialog(
        "deauth_dialog", "Start deauth?",
        "ch=6 broadcast dur=500 ms\nBSSID 00:11:22:33:44:55\nclient broadcast\nauthorised "
        "lab only",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK); /* cancel */
    press(AKN_KEY_BACK); /* back to command menu (Deauth still selected) */

    /* Beacon setup and confirm dialog. */
    press(AKN_KEY_DOWN); /* Deauth -> Beacon spam */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("beacon", true);
    assert_line("beacon", 20, "Beacon node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("beacon", 34, "Channel: 6", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("beacon", 48, "SSID: AKN-Lab", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("beacon", 62, "Interval: 100 ms", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("beacon", 76, "Duration: 30 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("beacon", 90, "Start beacon", AKN_THEME_FG, AKN_THEME_BG);
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("beacon_dialog", false);
    ui_port_narrow_assert_dialog(
        "beacon_dialog", "Start beacon spam?",
        "ch=6 int=100 ms dur=30 s\nSSID AKN-Lab\nnode will auto-stop at 60 s\nexit: node "
        "keeps running",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* confirm -> running */
    publish_tick(3500000u); /* ACK -> active */
    ui_port_narrow_assert_inside("beacon_run", true);
    assert_line("beacon_run", 20, "Beacon node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("beacon_run", 34, "ch=6 int=100 ms dur=30 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("beacon_run", 46, "elapsed 0 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("beacon_run", 58, "auto-stop at 60 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("beacon_run", 70, "OK/BACK: stop", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("beacon_run", 82, "exit: node keeps running", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* stop */
    publish_tick(3600000u); /* ACK */
    ui_port_narrow_assert_inside("beacon_res", true);
    assert_line("beacon_res", 20, "Beacon stopped: user", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("beacon_res", 32, "node 1", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("beacon_res", 44, "OK/BACK: menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
}

static void test_narrow_node_ble_screens(void)
{
    begin();
    press(AKN_KEY_OK); /* open */
    press(AKN_KEY_OK); /* discover */
    publish_tick(1000000u);
    publish_tick(2000000u);
    publish_tick(3000000u);
    press(AKN_KEY_DOWN); /* node 1 */
    press(AKN_KEY_OK);   /* command menu */

    ui_port_narrow_assert_inside("cmd_ble", true);
    assert_line("cmd_ble", 20, "Node 1  up12s", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("cmd_ble", 104, "BLE scan", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd_ble", 118, "BLE adv spam", AKN_THEME_FG, AKN_THEME_BG);

    /* BLE scan: running, list (two chunks, three devices), details. */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("ble_scan_run", true);
    assert_line("ble_scan_run", 20, "BLE scan", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ble_scan_run", 34, "waiting for chunks...", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_scan_run", 46, "passive 3 s window 6 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_scan_run", 228, "OK/BACK: stop", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(3100000u);
    ui_port_narrow_assert_inside("ble_list", true);
    assert_line("ble_list", 20, "BLE devs 3  chunks 2", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ble_list", 34, "Lab Beacon", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("ble_list", 46, "02:aa:bb:cc:dd:01 -45 dBm", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("ble_list", 60, "(no name)", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_list", 72, "02:aa:bb:cc:dd:02 -70 dBm", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_list", 86, "AKN Tag", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_list", 98, "02:aa:bb:cc:dd:03 -61 dBm", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_list", 228, "OK detail  BACK menu", AKN_THEME_FG, AKN_THEME_BG);

    press(AKN_KEY_OK); /* device 1 detail */
    ui_port_narrow_assert_inside("ble_detail1", true);
    assert_line("ble_detail1", 20, "02:aa:bb:cc:dd:01", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ble_detail1", 32, "type 1 rssi -45 len 21", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail1", 44, "flags 0x06", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail1", 56, "name Lab Beacon", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail1", 68, "mfg 4 bytes", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail1", 80, "beacon none", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail1", 228, "OK/BACK: list", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* device 2 detail, no name */
    ui_port_narrow_assert_inside("ble_detail2", true);
    assert_line("ble_detail2", 20, "02:aa:bb:cc:dd:02", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ble_detail2", 32, "type 0 rssi -70 len 3", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail2", 44, "flags 0x06", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail2", 56, "name (no name)", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail2", 68, "beacon none", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* device 3 detail, Eddystone URL */
    ui_port_narrow_assert_inside("ble_detail3", true);
    assert_line("ble_detail3", 20, "02:aa:bb:cc:dd:03", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ble_detail3", 32, "type 1 rssi -61 len 19", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail3", 44, "flags 0x06", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail3", 56, "name AKN Tag", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail3", 68, "svc16 5 bytes", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_detail3", 80, "beacon eddystone-url", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* list */
    press(AKN_KEY_BACK); /* command menu */

    /* BLE adv setup, dialog, running, stop and result. */
    for (int i = 0; i < 6; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("ble_setup", true);
    assert_line("ble_setup", 20, "BLE adv node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ble_setup", 34, "Mode: ADV flood", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("ble_setup", 48, "Channel: all", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_setup", 62, "Interval: 250 ms", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_setup", 76, "Duration: 10 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_setup", 90, "Start BLE adv", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_setup", 228, "OK select  BACK menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_RIGHT); /* mode UUID spam */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* channel 37 */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* interval 500 ms */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* duration 30 s */
    press(AKN_KEY_DOWN);  /* Start BLE adv */
    ui_port_narrow_assert_inside("ble_setup2", true);
    assert_line("ble_setup2", 34, "Mode: UUID spam", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_setup2", 48, "Channel: 37", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_setup2", 62, "Interval: 500 ms", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_setup2", 76, "Duration: 30 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_setup2", 90, "Start BLE adv", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("ble_adv_dialog", false);
    ui_port_narrow_assert_dialog(
        "ble_adv_dialog", "Start BLE adv spam?",
        "mode UUID spam ch=37 int=500 ms dur=30 s\nauthorised lab only\nnode will auto-stop "
        "at 60 s\nexit: node keeps running",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* confirm -> running */
    ui_port_narrow_assert_inside("ble_adv_run", true);
    assert_line("ble_adv_run", 20, "BLE adv node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ble_adv_run", 34, "mode UUID spam ch=37", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_adv_run", 46, "int=500 ms dur=30 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_adv_run", 58, "elapsed 0 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_adv_run", 70, "auto-stop at 60 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_adv_run", 82, "OK/BACK: stop", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("ble_adv_run", 94, "exit: node keeps running", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(3200000u); /* ACK -> active */
    press(AKN_KEY_BACK);    /* stop requested */
    ui_port_narrow_assert_inside("ble_adv_stop", true);
    assert_line("ble_adv_stop", 20, "BLE adv node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ble_adv_stop", 34, "Stopping adv...", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("ble_adv_stop", 46, "waiting for ACK", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_adv_stop", 228, "OK/BACK: stop", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(3300000u); /* STOP ACK */
    ui_port_narrow_assert_inside("ble_adv_res", true);
    assert_line("ble_adv_res", 20, "BLE adv stopped: user", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("ble_adv_res", 32, "node 1", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ble_adv_res", 44, "OK/BACK: menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
}

static void test_narrow_node_pmkid_screens(void)
{
    begin();
    press(AKN_KEY_OK); /* open */
    press(AKN_KEY_OK); /* discover */
    publish_tick(1000000u);
    publish_tick(2000000u);
    publish_tick(3000000u);
    press(AKN_KEY_DOWN); /* node 1 */
    press(AKN_KEY_OK);   /* command menu */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_UP); /* wrap through NFC/IR to PMKID capture (row 7) */
    }

    ui_port_narrow_assert_inside("cmd_pmkid", true);
    assert_line("cmd_pmkid", 132, "PMKID capture", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    press(AKN_KEY_OK);

    ui_port_narrow_assert_inside("pmkid_setup", true);
    assert_line("pmkid_setup", 20, "PMKID node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("pmkid_setup", 34, "Channel: 6", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("pmkid_setup", 48, "Duration: 10 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_setup", 62, "Start capture", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_setup", 78, "passive capture", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("pmkid_setup", 90, "no deauth from node", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_setup", 228, "OK select  BACK menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_RIGHT); /* channel 7 */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* duration 30 s */
    press(AKN_KEY_DOWN);  /* Start capture */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("pmkid_dialog", false);
    ui_port_narrow_assert_dialog(
        "pmkid_dialog", "Start PMKID capture?",
        "ch=7 dur=30 s\nauthorised lab only\npassive capture - no deauth from node\n"
        "exit: node keeps running",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* confirm */
    publish_tick(3200000u); /* ACK + result chunks */

    ui_port_narrow_assert_inside("pmkid_run", true);
    assert_line("pmkid_run", 20, "PMKID capture node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("pmkid_run", 34, "ch=7 dur=30 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_run", 46, "elapsed 0 s", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_run", 58, "found pmkid 1 hs 1", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_run", 70, "rx - eapol - (done)", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_run", 82, "BACK stops", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("pmkid_run", 94, "exit: node keeps running", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* stop requested */
    publish_tick(3300000u); /* DONE stopped */

    ui_port_narrow_assert_inside("pmkid_res", true);
    assert_line("pmkid_res", 20, "PMKID node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("pmkid_res", 32, "found pmkid 1 hs 1", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_res", 44, "rx 1234 eapol 45", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_res", 56, "stop:stopped tx2 rx3", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("pmkid_res", 70, "PMKID LabNet", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_res", 82, "00:11:22:33:44:55", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_res", 96, "HS LabNet", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_res", 108, "00:11:22:33:44:55", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("pmkid_res", 228, "OK save  BACK menu  U/D scroll", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* result -> command menu */
    press(AKN_KEY_BACK); /* command menu -> home */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
}

static void test_narrow_node_nfc_ir_screens(void)
{
    begin();
    press(AKN_KEY_OK); /* open */
    press(AKN_KEY_OK); /* discover */
    publish_tick(1000000u);
    publish_tick(2000000u);
    publish_tick(3000000u);
    press(AKN_KEY_DOWN); /* node 1 */
    press(AKN_KEY_OK);   /* command menu */
    for (int i = 0; i < 8; i++) {
        press(AKN_KEY_DOWN); /* wrap through the 11 rows to NFC read */
    }
    ui_port_narrow_assert_inside("cmd_nfc", true);
    assert_line("cmd_nfc", 132, "PMKID capture", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd_nfc", 146, "NFC read", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("cmd_nfc", 160, "IR capture", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd_nfc", 174, "IR send", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("cmd_nfc", 228, "OK run  BACK nodes", AKN_THEME_FG, AKN_THEME_BG);

    press(AKN_KEY_OK); /* NFC read */
    ui_port_narrow_assert_inside("nfc_run", true);
    assert_line("nfc_run", 20, "NFC node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("nfc_run", 34, "waiting for tag...", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("nfc_run", 46, "timeout 2 s", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(3100000u);
    ui_port_narrow_assert_inside("nfc_res", true);
    assert_line("nfc_res", 20, "NFC node 1", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("nfc_res", 32, "UID 04:11:22:33:44:55:66", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("nfc_res", 44, "ATQA 0x0044 SAK 0x00", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("nfc_res", 56, "type NTAG215", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("nfc_res", 68, "OK/BACK: menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK); /* result -> command menu (Ping) */
    press(AKN_KEY_DOWN); /* IR capture (index 9) */
    for (int i = 0; i < 8; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* IR capture */
    ui_port_narrow_assert_inside("ir_cap_run", true);
    assert_line("ir_cap_run", 20, "IR capture node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ir_cap_run", 34, "listening 2 s...", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_cap_run", 46, "point remote at node", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(3200000u);
    ui_port_narrow_assert_inside("ir_cap_res", true);
    assert_line("ir_cap_res", 20, "IR capture node 1", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("ir_cap_res", 32, "NEC addr=0x0010 cmd=0x12", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_cap_res", 44, "bits 8/8 r=0 t=0", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_cap_res", 56, "raw 68", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_cap_res", 68, "OK/BACK: menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK); /* menu */
    for (int i = 0; i < 10; i++) {
        press(AKN_KEY_DOWN); /* IR send (index 10) */
    }
    press(AKN_KEY_OK); /* IR send setup */
    ui_port_narrow_assert_inside("ir_send_setup", true);
    assert_line("ir_send_setup", 20, "IR send node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ir_send_setup", 34, "proto NEC", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_send_setup", 46, "addr 0x0010 cmd 0x12", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_send_setup", 60, "Repeats: 1", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    assert_line("ir_send_setup", 74, "Send code", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_send_setup", 228, "OK run  BACK menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_DOWN); /* Send code */
    press(AKN_KEY_OK);   /* confirm dialog */
    ui_port_narrow_assert_inside("ir_send_dialog", false);
    ui_port_narrow_assert_dialog(
        "ir_send_dialog", "Send IR code?",
        "proto NEC addr=0x0010 cmd=0x12\nrepeats=1\nauthorised lab only\nown devices only",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* confirm */
    ui_port_narrow_assert_inside("ir_send_run", true);
    assert_line("ir_send_run", 20, "IR send node 1", AKN_THEME_ACCENT, AKN_THEME_BG);
    assert_line("ir_send_run", 34, "proto NEC repeats 1", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_send_run", 46, "waiting for ACK", AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(3300000u);
    ui_port_narrow_assert_inside("ir_send_res", true);
    assert_line("ir_send_res", 20, "IR sent node 1", AKN_THEME_ACTIVE, AKN_THEME_BG);
    assert_line("ir_send_res", 32, "proto NEC repeats 1", AKN_THEME_FG, AKN_THEME_BG);
    assert_line("ir_send_res", 44, "OK/BACK: menu", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* menu */
    press(AKN_KEY_BACK); /* home */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_narrow_node_screens);
    RUN_TEST(test_narrow_node_ble_screens);
    RUN_TEST(test_narrow_node_pmkid_screens);
    RUN_TEST(test_narrow_node_nfc_ir_screens);
    return UNITY_END();
}
