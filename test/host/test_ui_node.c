/*
 * test_ui_node.c — the real Node: Link app on the host UI test port (TASKS.md
 * AKN-0030, ADR-0077; BLE AKN-0031): warning, open, discovery and node list,
 * command menu, Ping, Status, Scan APs, Deauth (confirm/DEAUTH_DONE), Beacon
 * spam (confirm/running/Stop), BLE scan (two chunks, list/detail), BLE adv
 * spam (setup/confirm/user stop/duration stop/60 s auto-stop/busy/NOT_RUNNING),
 * timeouts, radio open failure, exit while running ("node keeps running;
 * radio released") and no SSID/MAC/BLE name/address in logs.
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
#include "akn_storage.h"
#include "akn_ui.h"
#include "node_proto.h"
#include "ui_port.h"
#include "ui_port_node_link.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_node;
static const akn_app_t *const k_apps[] = {&app_node};
static bool s_inited;

void setUp(void)
{}
void tearDown(void)
{
    (void)akn_ui_pop_to_root();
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

static void assert_no_identifiers(void)
{
    for (size_t i = 0; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "02:41"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "00:11"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "LabNet"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "OpenLab"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "AKN-Lab"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "AKN-Test"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "02:aa"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "Lab Beacon"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "AKN Tag"), line);
    }
}

static void open_and_discover(void)
{
    press(AKN_KEY_OK); /* warning -> open */
    TEST_ASSERT_TRUE(ui_port_node_link_is_open());
    press(AKN_KEY_OK); /* Discover nodes */
    publish_tick(1000000u);
    publish_tick(2000000u);
    publish_tick(3000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: discover done count=1 result=ok"));
    press(AKN_KEY_DOWN); /* Discover -> node 1 */
    press(AKN_KEY_OK);   /* select node */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: select node=1"));
}

static void test_full_flow_and_no_identifiers_in_logs(void)
{
    begin();
    TEST_ASSERT_TRUE(ui_port_log_contains("node: start"));
    TEST_ASSERT_FALSE(ui_port_node_link_is_open());
    open_and_discover();
    TEST_ASSERT_TRUE(ui_port_log_contains("node: open ch=1 single radio: node link owns Wi-Fi"));
    TEST_ASSERT_EQUAL_UINT8(1u, ui_port_node_link_channel());

    /* Ping. */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ping start node=1"));
    publish_tick(3100000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ping done uptime=12"));
    press(AKN_KEY_OK); /* result -> command menu */

    /* Status. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    publish_tick(3200000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: status done ch=1 tx_ok=42 tx_err=3 last_err=0"));
    press(AKN_KEY_OK);

    /* Scan APs (two chunks). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    publish_tick(3300000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: scan done chunks=2 aps=3"));
    press(AKN_KEY_DOWN); /* scroll the AP list */
    press(AKN_KEY_BACK);

    /* Deauth (broadcast, defaults ch=6 500 ms). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* -> deauth setup */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* Start deauth -> confirm dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start deauth?\""));
    TEST_ASSERT_TRUE(ui_port_log_contains("node: deauth confirm ch=6 dur=500 broadcast=1"));
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: deauth start node=1 ch=6 dur=500 broadcast=1"));
    publish_tick(3400000u);
    TEST_ASSERT_TRUE(
        ui_port_log_contains("node: deauth done sent=5 tx_ok=5 tx_err=0 reason=completed"));
    press(AKN_KEY_OK);

    /* Beacon spam (defaults ch=6 100 ms 30 s). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* -> beacon setup */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* Start beacon -> confirm dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start beacon spam?\""));
    TEST_ASSERT_TRUE(ui_port_log_contains("node: beacon confirm ch=6 int=100 dur=30000 ssid_len=7"));
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: beacon start node=1 ch=6 int=100 dur=30000"));
    publish_tick(3500000u); /* ACK -> active */
    publish_tick(4600000u); /* elapsed tick */
    TEST_ASSERT_FALSE(ui_port_log_contains("node: beacon done reason="));
    press(AKN_KEY_BACK); /* Stop */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: beacon stop requested"));
    publish_tick(4700000u); /* BEACON_STOP ACK */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: beacon done reason=user auto=0"));
    press(AKN_KEY_OK); /* result -> cmd */
    press(AKN_KEY_BACK); /* cmd -> home */
    press(AKN_KEY_BACK); /* exit app */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
    TEST_ASSERT_FALSE(ui_port_node_link_is_open());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_node_link_closes());
    assert_no_identifiers();
}

static void test_deauth_target_toggle_and_cancel(void)
{
    begin();
    open_and_discover();
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* deauth setup */
    press(AKN_KEY_OK); /* target toggle broadcast -> client */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: deauth target broadcast=0"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Channel row */
    press(AKN_KEY_RIGHT); /* channel 6 -> 7 */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: deauth channel 7"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: deauth confirm ch=7 dur=500 broadcast=0"));
    press(AKN_KEY_BACK); /* cancel dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: deauth cancelled"));
    TEST_ASSERT_TRUE(ui_port_node_link_is_open());
}

static void test_ping_timeout_retries_and_result(void)
{
    begin();
    open_and_discover();
    ui_port_node_link_set_silent(true);
    press(AKN_KEY_OK); /* Ping */
    publish_tick(4000000u);
    publish_tick(5000000u);
    publish_tick(6000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ping done result=timeout"));
    press(AKN_KEY_OK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_node_link_is_open());
}

static void test_exit_while_beacon_running_releases_radio(void)
{
    begin();
    open_and_discover();
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* beacon setup */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* confirm dialog */
    press(AKN_KEY_OK); /* confirm */
    publish_tick(3500000u); /* ACK -> active */
    TEST_ASSERT_TRUE(ui_port_node_link_is_open());
    ui_port_key(AKN_KEY_BACK, AKN_KEY_LONG);
    frame();
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "node: exit: node keeps running; radio released (state=beacon active)"));
    TEST_ASSERT_FALSE(ui_port_node_link_is_open());
    TEST_ASSERT_FALSE(ui_port_node_link_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
}

static void test_radio_open_failure_alerts_and_stays_closed(void)
{
    begin();
    ui_port_node_link_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: open failed"));
    TEST_ASSERT_FALSE(ui_port_node_link_is_open());
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Radio error\""));
    press(AKN_KEY_OK); /* dismiss alert */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
    assert_no_identifiers();
}

static void test_ble_scan_list_detail_and_no_identifiers(void)
{
    begin();
    open_and_discover();
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* BLE scan */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble scan start node=1 dur=3"));
    publish_tick(3100000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble scan done chunks=2 devs=3"));
    TEST_ASSERT_FALSE(ui_port_log_contains("node: ble scan done result="));
    press(AKN_KEY_OK);   /* detail device 1 */
    press(AKN_KEY_OK);   /* back to list */
    press(AKN_KEY_DOWN); /* device 2 */
    press(AKN_KEY_DOWN); /* device 3 */
    press(AKN_KEY_OK);   /* detail device 3 (Eddystone URL) */
    press(AKN_KEY_BACK); /* back to list */
    press(AKN_KEY_UP);   /* device 2 */
    press(AKN_KEY_OK);   /* detail device 2 (no name) */
    press(AKN_KEY_BACK); /* back to list */
    press(AKN_KEY_BACK); /* command menu */
    press(AKN_KEY_BACK); /* home */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
    assert_no_identifiers();
}

static void test_ble_adv_setup_confirm_user_stop(void)
{
    begin();
    open_and_discover();
    for (int i = 0; i < 6; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);    /* BLE adv spam setup */
    press(AKN_KEY_RIGHT); /* mode -> UUID spam */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv mode 2"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* channel -> 37 */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv channel 37"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* interval -> 500 ms */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv interval 500"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* duration -> 30 s */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv duration 30"));
    press(AKN_KEY_DOWN); /* Start BLE adv */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start BLE adv spam?\""));
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv confirm mode=2 ch=37 int=500 dur=30"));
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(
        ui_port_log_contains("node: ble adv start node=1 mode=2 ch=37 int=500 dur=30"));
    publish_tick(3200000u); /* ACK -> active */
    TEST_ASSERT_FALSE(ui_port_log_contains("node: ble adv done reason="));
    press(AKN_KEY_BACK); /* stop requested */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv stop requested"));
    publish_tick(3300000u); /* BLE_ADV_STOP ACK */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv done reason=user auto=0"));
    press(AKN_KEY_OK);   /* result -> command menu */
    press(AKN_KEY_BACK); /* home */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
    assert_no_identifiers();
}

static void test_ble_adv_duration_stop_and_auto_stop_60s(void)
{
    begin();
    open_and_discover();
    for (int i = 0; i < 6; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* setup */
    for (int i = 0; i < 3; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_RIGHT); /* duration 10 -> 30 s */
    press(AKN_KEY_DOWN);  /* Start */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv start node=1 mode=1 ch=0 int=250 dur=30"));
    publish_tick(4100000u); /* ACK -> active at 4.1 s; requested stop at 34.1 s */
    publish_tick(34100000u);
    TEST_ASSERT_FALSE(ui_port_log_contains("node: ble adv done reason="));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_BLE_ADV_STOP, ui_port_node_link_last_frame()[5]);
    publish_tick(34200000u); /* STOP ACK */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv done reason=duration auto=0"));
    press(AKN_KEY_OK);  /* back to command menu, selection reset to Ping */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_UP); /* wrap through NFC/IR/PMKID to BLE adv spam */
    }

    /* Duration 60 s: the node's own 60 s limit ends it, no STOP frame. */
    press(AKN_KEY_OK); /* setup */
    for (int i = 0; i < 3; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_RIGHT); /* kept at 30 s from the run above -> 60 */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv duration 60"));
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv start node=1 mode=1 ch=0 int=250 dur=60"));
    publish_tick(35000000u); /* ACK -> active at 35 s; auto-stop at 95 s */
    unsigned tx = ui_port_node_link_tx_count();
    publish_tick(95200000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv done reason=auto-stop auto=1"));
    TEST_ASSERT_EQUAL_UINT(tx, ui_port_node_link_tx_count());
    press(AKN_KEY_OK);   /* result -> command menu */
    press(AKN_KEY_BACK); /* home */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
    assert_no_identifiers();
}

static void test_ble_adv_busy_and_presumed_stopped(void)
{
    begin();
    open_and_discover();
    ui_port_node_link_ble_busy(true);
    for (int i = 0; i < 6; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* setup, Start row first */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* confirm dialog */
    press(AKN_KEY_OK); /* confirm */
    publish_tick(3200000u); /* ERROR BUSY */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv done result=error"));
    press(AKN_KEY_OK); /* result -> command menu */
    TEST_ASSERT_TRUE(ui_port_node_link_is_open());

    /* Stop answered NOT_RUNNING: report auto-stop. */
    ui_port_node_link_ble_busy(false);
    ui_port_node_link_ble_not_running(true);
    for (int i = 0; i < 6; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* setup */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    publish_tick(3300000u); /* ACK -> active */
    press(AKN_KEY_BACK);    /* stop */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv stop requested"));
    publish_tick(3400000u); /* ACK NOT_RUNNING */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ble adv done reason=auto-stop auto=1"));
    press(AKN_KEY_OK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    assert_no_identifiers();
}

static void pmkid_open_setup(void)
{
    /* Command menu -> PMKID capture (now row 7 of 11; 4x UP wraps there). */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_UP);
    }
    press(AKN_KEY_OK);
}

static void test_pmkid_setup_confirm_stop_result_and_save(void)
{
    begin();
    ui_port_storage_clear_files();
    ui_port_storage_set_text_max(16384);
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1000000u, 999000u);
    open_and_discover();
    pmkid_open_setup();
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid setup ch=6 dur=10"));
    press(AKN_KEY_RIGHT); /* channel 6 -> 7 */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid channel 7"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* duration 10 -> 30 s */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid duration 30"));
    press(AKN_KEY_DOWN); /* Start capture */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start PMKID capture?\""));
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid confirm ch=7 dur=30"));
    press(AKN_KEY_OK); /* confirm -> start */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid start node=1 ch=7 dur=30"));
    publish_tick(2000000u); /* ACK + result chunks -> running on capture channel */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid tuned ch=7"));
    TEST_ASSERT_EQUAL_UINT8(7u, ui_port_node_link_channel());
    TEST_ASSERT_FALSE(ui_port_log_contains("node: pmkid done"));
    press(AKN_KEY_BACK); /* stop */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid stop requested"));
    TEST_ASSERT_EQUAL_UINT8(NODE_MSG_PMKID_STOP, ui_port_node_link_last_frame()[5]);
    publish_tick(2100000u); /* DONE on the capture channel */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "node: pmkid done reason=stopped pmkid=1 hs=1 rx=1234 eapol=45 txerr=2 rxerr=3"));
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid radio restored ch=1"));
    TEST_ASSERT_EQUAL_UINT8(1u, ui_port_node_link_channel());
    press(AKN_KEY_OK); /* save .22000 */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid saved findings=2"));
    const char *file = ui_port_storage_file("node_pmkid_0001.22000");
    TEST_ASSERT_NOT_NULL(file);
    TEST_ASSERT_EQUAL_size_t(81u + 1u + 400u + 1u, strlen(file));
    TEST_ASSERT_EQUAL_MEMORY("WPA*01*", file, 7u);
    TEST_ASSERT_NOT_NULL(strstr(file, "WPA*02*"));
    press(AKN_KEY_OK);   /* saved -> command menu */
    press(AKN_KEY_BACK); /* home */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
    assert_no_identifiers();
}

static void test_pmkid_complete_on_start_save_numbering_and_busy(void)
{
    begin();
    ui_port_storage_clear_files();
    ui_port_storage_set_text_max(16384);
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1000000u, 999000u);
    ui_port_storage_add_file("node_pmkid_0005.22000", "WPA*01*old\n");
    ui_port_node_link_pmkid_complete_on_start(true);
    open_and_discover();
    pmkid_open_setup();
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Start capture */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid confirm ch=6 dur=10"));
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid start node=1 ch=6 dur=10"));
    publish_tick(3000000u); /* ACK + chunks + DONE completed */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "node: pmkid done reason=completed pmkid=1 hs=1 rx=1234 eapol=45 txerr=2 rxerr=3"));
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid radio restored ch=1"));
    TEST_ASSERT_EQUAL_UINT8(1u, ui_port_node_link_channel());
    press(AKN_KEY_OK); /* save -> next index after 0005 */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid saved findings=2"));
    const char *saved = ui_port_storage_file("node_pmkid_0006.22000");
    TEST_ASSERT_NOT_NULL(saved);
    TEST_ASSERT_EQUAL_MEMORY("WPA*01*", saved, 7u);
    TEST_ASSERT_NOT_NULL(ui_port_storage_file("node_pmkid_0005.22000"));
    press(AKN_KEY_BACK); /* saved -> command menu */

    /* Node busy on start -> ERROR(BUSY) result screen. */
    ui_port_node_link_pmkid_complete_on_start(false);
    ui_port_node_link_pmkid_busy(true);
    pmkid_open_setup();
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* confirm */
    publish_tick(4000000u); /* ERROR BUSY */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: pmkid done result=error"));
    press(AKN_KEY_BACK); /* result -> command menu */
    press(AKN_KEY_BACK); /* home */
    press(AKN_KEY_BACK); /* exit */
    assert_no_identifiers();
}

static void menu_select(size_t index)
{
    for (size_t i = 0u; i < index; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
}

static void test_nfc_and_ir_commands_and_logs(void)
{
    begin();
    open_and_discover();

    /* NFC read: tag found; UID/ATQA/SAK/type on screen, never in logs. */
    menu_select(8u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: nfc start node=1 timeout=2"));
    publish_tick(3100000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: nfc done found=1 type=2"));
    press(AKN_KEY_OK); /* result -> menu */

    /* IR capture: NEC code, stored as the last captured code. */
    menu_select(9u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir capture start node=1 dur=2"));
    publish_tick(3200000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir capture done proto=NEC raw=68"));
    press(AKN_KEY_OK);

    /* IR send: repeats 1..2, confirm dialog, ACK. */
    menu_select(10u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir send setup proto=NEC repeats=1"));
    press(AKN_KEY_RIGHT); /* repeats 2 */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir send repeats 2"));
    press(AKN_KEY_DOWN); /* Send code */
    press(AKN_KEY_OK);   /* confirm dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Send IR code?\""));
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir send confirm proto=NEC repeats=2"));
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir send start node=1 proto=NEC repeats=2"));
    publish_tick(3300000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir send done proto=NEC repeats=2 result=ok"));
    press(AKN_KEY_OK);

    /* Node busy -> ERROR(BUSY) mapped to the result screen. */
    ui_port_node_link_ext_busy(true);
    menu_select(10u);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    publish_tick(3400000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir send done result=error"));
    press(AKN_KEY_OK);

    /* NFC no tag and IR no signal are honest results. */
    ui_port_node_link_ext_busy(false);
    ui_port_node_link_nfc_no_tag(true);
    menu_select(8u);
    publish_tick(3500000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: nfc done found=0 no_tag=1"));
    press(AKN_KEY_OK);
    ui_port_node_link_nfc_no_tag(false);
    ui_port_node_link_ir_capture_empty(true);
    menu_select(9u);
    publish_tick(3600000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir capture done proto=RAW raw=0"));
    press(AKN_KEY_OK);
    ui_port_node_link_ir_capture_empty(false);

    /* Timeout (node silent): NFC read finishes with timeout. */
    ui_port_node_link_set_silent(true);
    menu_select(8u);
    publish_tick(3700000u);
    publish_tick(7000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: nfc done result=timeout"));
    press(AKN_KEY_OK);
    ui_port_node_link_set_silent(false);

    /* No UID, address or command in the console log. */
    for (size_t i = 0u; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "04:11"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "0x0044"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "addr="), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "cmd="), line);
    }
    press(AKN_KEY_BACK); /* menu -> home */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
    assert_no_identifiers();
}

static void test_ir_send_without_capture_is_refused(void)
{
    begin();
    open_and_discover();
    menu_select(10u);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: ir send refused: no capture"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"No IR code\""));
    press(AKN_KEY_OK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("node: closed"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_full_flow_and_no_identifiers_in_logs);
    RUN_TEST(test_deauth_target_toggle_and_cancel);
    RUN_TEST(test_ping_timeout_retries_and_result);
    RUN_TEST(test_exit_while_beacon_running_releases_radio);
    RUN_TEST(test_radio_open_failure_alerts_and_stays_closed);
    RUN_TEST(test_ble_scan_list_detail_and_no_identifiers);
    RUN_TEST(test_ble_adv_setup_confirm_user_stop);
    RUN_TEST(test_ble_adv_duration_stop_and_auto_stop_60s);
    RUN_TEST(test_ble_adv_busy_and_presumed_stopped);
    RUN_TEST(test_pmkid_setup_confirm_stop_result_and_save);
    RUN_TEST(test_pmkid_complete_on_start_save_numbering_and_busy);
    RUN_TEST(test_nfc_and_ir_commands_and_logs);
    RUN_TEST(test_ir_send_without_capture_is_refused);
    return UNITY_END();
}
