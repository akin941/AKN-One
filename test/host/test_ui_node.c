/*
 * test_ui_node.c — the real Node: Link app on the host UI test port (TASKS.md
 * AKN-0030, ADR-0077): warning, open, discovery and node list, command menu,
 * Ping, Status, Scan APs, Deauth (confirm/DEAUTH_DONE), Beacon spam
 * (confirm/running/Stop), timeouts, radio open failure, exit while running
 * ("node keeps running; radio released") and no SSID/MAC in logs.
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
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_node_link.h"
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

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_full_flow_and_no_identifiers_in_logs);
    RUN_TEST(test_deauth_target_toggle_and_cancel);
    RUN_TEST(test_ping_timeout_retries_and_result);
    RUN_TEST(test_exit_while_beacon_running_releases_radio);
    RUN_TEST(test_radio_open_failure_alerts_and_stays_closed);
    return UNITY_END();
}
