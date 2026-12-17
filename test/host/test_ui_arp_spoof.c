/*
 * test_ui_arp_spoof.c — the real Net: ARP Spoof app on the host UI test port
 * (TASKS.md AKN-0022, ADR-0071): warning accept, channel picker (survey AP
 * and manual), setup fields/editor/validation, mode/interval/duration,
 * confirmation dialog, poison rounds, forwarding mode RX rewrite,
 * poison-only label, stop/restore outcome, radio open failure, TX error,
 * long-BACK exit while running and no IP/MAC identifiers in the log.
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
#include "net_arp.h"
#include "net_l2.h"
#include "survey.h"
#include "ui_port.h"
#include "ui_port_net_attack.h"
#include "ui_port_wifi.h"
#include "unity.h"

extern const akn_app_t app_net_attack;
static const akn_app_t *const k_apps[] = {&app_net_attack};
static bool s_inited;

static const uint8_t k_bssid1[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_bssid2[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x66};

static void add_ap(wifi_survey_t *s, const uint8_t *bssid, const char *ssid, uint8_t ch)
{
    dot11_frame_t f;
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_BEACON;
    f.has_channel = true;
    f.channel = ch;
    f.addr1 = bssid;
    f.addr2 = bssid;
    f.addr3 = bssid;
    f.has_bss = true;
    f.ssid = (const uint8_t *)ssid;
    f.ssid_len = (uint8_t)strlen(ssid);
    f.has_capability = true;
    f.capability = 0x0001u;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(s, &f, -48, 1000000u));
}

static void make_survey(wifi_survey_t *s)
{
    survey_init(s);
    survey_set_channel(s, 6);
    add_ap(s, k_bssid1, "Akn", 6);
    add_ap(s, k_bssid2, "OpenLab", 11);
    TEST_ASSERT_EQUAL_UINT16(2, s->ap_count);
}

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

static void begin(const wifi_survey_t *survey)
{
    if (!s_inited) {
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
        s_inited = true;
    }
    hal_host_set_now_us(0);
    ui_port_wifi_reset();
    ui_port_net_attack_reset();
    ui_port_wifi_set_survey(survey);
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("arpspoof"));
    frame();
}

static void assert_no_identifiers(void)
{
    for (size_t i = 0; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "192.168"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "aa:bb"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "00:11"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "02:00"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "Akn"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "OpenLab"), line);
    }
}

static void editor_replace(const char *old, const char *next, const char *alphabet)
{
    for (size_t i = 0u; i < strlen(old); i++) {
        press(AKN_KEY_LEFT);
        press(AKN_KEY_OK);
    }
    for (const char *p = next; *p != '\0'; p++) {
        press(AKN_KEY_RIGHT);
        press(AKN_KEY_DOWN);
        const char *at = strchr(alphabet, *p);
        TEST_ASSERT_NOT_NULL(at);
        size_t idx = (size_t)(at - alphabet);
        for (size_t k = 0u; k < idx; k++) {
            press(AKN_KEY_DOWN);
        }
    }
}

static void goto_start_row(void)
{
    for (int i = 0; i < 8; i++) {
        press(AKN_KEY_DOWN);
    }
}

static void test_forward_run_trigger_stop_restore_and_exit(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: open ch=6 survey=on"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());

    press(AKN_KEY_OK); /* warn -> channel */
    press(AKN_KEY_OK); /* AP 1 -> setup */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: channel 6 source=survey"));

    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN); /* -> Mode */
    }
    press(AKN_KEY_RIGHT);
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: mode forward"));
    press(AKN_KEY_DOWN); /* Interval */
    press(AKN_KEY_RIGHT);
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: interval 2000"));
    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_RIGHT);
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: duration 30"));
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);   /* dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start ARP spoof?\""));
    TEST_ASSERT_TRUE(
        ui_port_log_contains("arpspoof: confirm mode=forward ch=6 interval=2000 duration=30000"));
    press(AKN_KEY_BACK); /* cancel */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: start cancelled"));
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());

    press(AKN_KEY_OK); /* dialog again */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_net_attack_is_open());
    TEST_ASSERT_TRUE(ui_port_net_attack_monitor_on());
    TEST_ASSERT_TRUE(ui_port_net_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT8(6, ui_port_net_attack_channel());
    TEST_ASSERT_TRUE(
        ui_port_log_contains("arpspoof: start mode=forward ch=6 interval=2000 duration=30000"));

    publish_tick(0u);
    TEST_ASSERT_EQUAL_UINT(2, ui_port_net_attack_frames());
    const uint8_t *f;
    size_t flen = ui_port_net_attack_frame(0u, &f);
    TEST_ASSERT_TRUE(flen > 32u);
    net_l2_data_t d;
    net_arp_msg_t m;
    TEST_ASSERT_TRUE(net_l2_parse_data(f, flen, &d));
    TEST_ASSERT_TRUE(d.from_ds);
    TEST_ASSERT_TRUE(net_arp_parse_frame(f, flen, &m));
    TEST_ASSERT_EQUAL_UINT16(NET_ARP_OP_REPLY, m.op);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, m.spa); /* gateway ip poisoned at victim */
    TEST_ASSERT_EQUAL_UINT8(0x02, m.sha[0]);     /* attacker MAC */
    flen = ui_port_net_attack_frame(1u, &f);
    TEST_ASSERT_TRUE(net_l2_parse_data(f, flen, &d));
    TEST_ASSERT_TRUE(d.to_ds);
    TEST_ASSERT_TRUE(net_arp_parse_frame(f, flen, &m));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80164u, m.spa); /* victim ip poisoned at gateway */

    /* Forwarding: a victim->gateway frame is rewritten with the attacker MAC. */
    const uint8_t payload[8] = {0x45, 0, 0, 0, 0, 1, 2, 3};
    uint8_t rx[96];
    size_t rn = net_l2_build_data(
        true, false, k_bssid1, (const uint8_t[]){0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01}, k_bssid1,
        0x0042u, NET_L2_ETHERTYPE_IPV4, payload, sizeof payload, rx, sizeof rx);
    TEST_ASSERT_TRUE(rn > 32u);
    ui_port_net_attack_rx_push(rx, rn);
    publish_tick(500000u);
    TEST_ASSERT_EQUAL_UINT(3, ui_port_net_attack_frames());
    flen = ui_port_net_attack_frame(2u, &f);
    TEST_ASSERT_TRUE(net_l2_parse_data(f, flen, &d));
    TEST_ASSERT_EQUAL_UINT8(0x02, d.addr2[0]);
    TEST_ASSERT_EQUAL_UINT16(0x0042, d.seq_ctrl);
    TEST_ASSERT_EQUAL_size_t(sizeof payload, d.payload_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(payload, d.payload, sizeof payload);

    press(AKN_KEY_BACK); /* stop: restore sent, radio closed */
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_net_attack_monitor_on());
    TEST_ASSERT_FALSE(ui_port_net_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT(1, ui_port_net_attack_closes());
    TEST_ASSERT_EQUAL_UINT(9, ui_port_net_attack_frames()); /* 2 poison + 1 fwd + 6 restore */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "arpspoof: stop reason=user poison=2 restore=6 restore_ok=1 rx=1 fwd=1 fwd_err=0"));
    /* Restore pair: victim gets the real gateway MAC, gateway the real victim MAC. */
    flen = ui_port_net_attack_frame(3u, &f);
    TEST_ASSERT_TRUE(net_arp_parse_frame(f, flen, &m));
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_bssid1, m.sha, 6);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, m.spa);
    flen = ui_port_net_attack_frame(4u, &f);
    TEST_ASSERT_TRUE(net_arp_parse_frame(f, flen, &m));
    TEST_ASSERT_EQUAL_UINT8(0xAA, m.sha[0]);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80164u, m.spa);

    press(AKN_KEY_OK);   /* result -> setup */
    press(AKN_KEY_BACK); /* setup -> channel */
    press(AKN_KEY_BACK); /* channel -> warning */
    press(AKN_KEY_BACK); /* warning -> launcher (on_stop) */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: closed"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    assert_no_identifiers();
}

static void test_manual_channel_poison_only_and_rx_not_forwarded(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);

    press(AKN_KEY_OK); /* warn -> channel (AP1, AP2, Manual) */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);  /* Manual */
    press(AKN_KEY_RIGHT); /* ch 7 */
    press(AKN_KEY_RIGHT); /* ch 8 */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: channel 8 source=manual"));
    press(AKN_KEY_OK); /* -> setup */
    goto_start_row();
    press(AKN_KEY_OK); /* dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "arpspoof: confirm mode=poison-only ch=8 interval=1000 duration=10000"));
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_EQUAL_UINT8(8, ui_port_net_attack_channel());
    TEST_ASSERT_TRUE(
        ui_port_log_contains("arpspoof: start mode=poison-only ch=8 interval=1000 duration=10000"));
    publish_tick(0u);
    TEST_ASSERT_EQUAL_UINT(2, ui_port_net_attack_frames());

    const uint8_t payload[6] = {1, 2, 3, 4, 5, 6};
    uint8_t rx[80];
    size_t rn = net_l2_build_data(
        true, false, k_bssid1, (const uint8_t[]){0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01}, k_bssid1, 0u,
        NET_L2_ETHERTYPE_IPV4, payload, sizeof payload, rx, sizeof rx);
    ui_port_net_attack_rx_push(rx, rn);
    publish_tick(500000u);
    TEST_ASSERT_EQUAL_UINT(2, ui_port_net_attack_frames()); /* counted, not forwarded */

    press(AKN_KEY_BACK);                                    /* stop -> restore */
    TEST_ASSERT_EQUAL_UINT(8, ui_port_net_attack_frames()); /* 2 poison + 6 restore */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "arpspoof: stop reason=user poison=2 restore=6 restore_ok=1 rx=1 fwd=0 fwd_err=0"));
    assert_no_identifiers();
}

static void test_invalid_field_and_open_failure_and_exit_while_running(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);
    press(AKN_KEY_OK); /* warn -> channel */
    press(AKN_KEY_OK); /* AP1 -> setup */

    press(AKN_KEY_OK); /* edit victim IP */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: edit victim ip"));
    editor_replace("192.168.1.100", "999.1.1.1", "0123456789.");
    press(AKN_KEY_BACK); /* finish editor */
    goto_start_row();
    press(AKN_KEY_OK); /* start -> invalid alert, no dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: confirm refused: bad fields"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Invalid setup\""));
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    press(AKN_KEY_OK);   /* close alert */
    press(AKN_KEY_BACK); /* setup -> channel */
    press(AKN_KEY_BACK); /* channel -> warning */
    press(AKN_KEY_BACK); /* exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: closed"));

    /* Radio open failure: alert naming the reason, nothing runs; setup stays. */
    begin(&survey);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    goto_start_row();
    ui_port_net_attack_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm -> open fails */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: radio open failed: I/O error"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Radio error\""));
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    TEST_ASSERT_EQUAL_UINT(0, ui_port_net_attack_opens());
    TEST_ASSERT_FALSE(ui_port_net_attack_tick_running());
    press(AKN_KEY_OK); /* close alert */

    /* Recovery, launch, then long-BACK exits while running: restore + close. */
    press(AKN_KEY_OK); /* start row -> dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_net_attack_is_open());
    publish_tick(0u);
    TEST_ASSERT_EQUAL_UINT(2, ui_port_net_attack_frames());
    ui_port_key(AKN_KEY_BACK, AKN_KEY_LONG);
    frame();
    frame();
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_net_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT(1, ui_port_net_attack_closes());
    TEST_ASSERT_EQUAL_UINT(8, ui_port_net_attack_frames()); /* 2 poison + 6 restore */
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: exit restore=6 restore_ok=1 poison=2"));
    TEST_ASSERT_TRUE(ui_port_log_contains("arpspoof: closed"));
    assert_no_identifiers();
}

static void test_tx_failure_stops_error_and_restore_reports_err(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    goto_start_row();
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_net_attack_is_open());

    ui_port_net_attack_fail_tx(AKN_ERR_IO);
    publish_tick(0u); /* both poison frames fail -> stop(error) + restore fails */
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_net_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT(0, ui_port_net_attack_frames());
    TEST_ASSERT_EQUAL_UINT(8, ui_port_net_attack_tx_errors()); /* 2 poison + 6 restore */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "arpspoof: stop reason=error poison=0 restore=0 restore_ok=0 rx=0 fwd=0 fwd_err=0"));
    assert_no_identifiers();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_forward_run_trigger_stop_restore_and_exit);
    RUN_TEST(test_manual_channel_poison_only_and_rx_not_forwarded);
    RUN_TEST(test_invalid_field_and_open_failure_and_exit_while_running);
    RUN_TEST(test_tx_failure_stops_error_and_restore_reports_err);
    return UNITY_END();
}
