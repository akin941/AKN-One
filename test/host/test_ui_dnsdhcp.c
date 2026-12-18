/*
 * test_ui_dnsdhcp.c — the real Net: DNS/DHCP app on the host UI test port
 * (TASKS.md AKN-0023, ADR-0072): tool menu, warnings, channel picker, DNS
 * setup/rules editor/confirmation/run/spoofed answer/forward/restore, DHCP
 * setup/confirmation/run/stop, open/TX failures, exit while running and no
 * IP/MAC/domain identifiers in logs.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_input.h"
#include "akn_ui.h"
#include "net_arp.h"
#include "net_dhcp_flood.h"
#include "net_dns_spoof.h"
#include "net_ip_udp.h"
#include "net_l2.h"
#include "survey.h"
#include "ui_port.h"
#include "ui_port_net_attack.h"
#include "ui_port_wifi.h"
#include "unity.h"

extern const akn_app_t app_net_dnsdhcp;
static const akn_app_t *const k_apps[] = {&app_net_dnsdhcp};
static bool s_inited;

static const uint8_t k_bssid1[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_bssid2[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x66};
static const uint8_t k_victim_mac[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
static const uint8_t k_gateway_mac[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_attacker_mac[6] = {0x02, 0x00, 0x00, 0x00, 0x00, 0x01};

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
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("dnsdhcp"));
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
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "example.test"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "other.test"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "10.0.0"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "Akn"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "OpenLab"), line);
    }
}

static size_t put_u16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)((v >> 8) & 0xFFu);
    p[1] = (uint8_t)(v & 0xFFu);
    return 2u;
}

static uint16_t rd_u16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t rd_u32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

/* Build one victim->gateway UDP/53 DNS query frame (default app MACs/IPs). */
static size_t query_frame(const char *name, uint16_t id, uint16_t sport, uint8_t *out, size_t cap)
{
    uint8_t dns[256];
    memset(dns, 0, 12u);
    (void)put_u16(&dns[0], id);
    (void)put_u16(&dns[2], 0x0100u);
    (void)put_u16(&dns[4], 1u);
    size_t o = 12u;
    const char *p = name;
    while (*p != '\0') {
        const char *dot = strchr(p, '.');
        size_t l = dot != NULL ? (size_t)(dot - p) : strlen(p);
        dns[o++] = (uint8_t)l;
        memcpy(&dns[o], p, l);
        o += l;
        if (dot == NULL) {
            break;
        }
        p = dot + 1;
    }
    dns[o++] = 0u;
    o += put_u16(&dns[o], 1u);
    o += put_u16(&dns[o], 1u);
    uint8_t udp[8 + 256];
    size_t ulen = net_ipudp_build(0xC0A80164u, 0xC0A80101u, sport, 53u, dns, o, udp, sizeof udp);
    TEST_ASSERT_TRUE(ulen > 0u);
    uint8_t ip[20 + sizeof udp];
    size_t ilen = net_ipudp_ipv4_build(NET_IPUDP_PROTO_UDP, 0xC0A80164u, 0xC0A80101u, 64u, 0x3333u, udp,
                                 ulen, ip, sizeof ip);
    TEST_ASSERT_TRUE(ilen > 0u);
    size_t fn = net_l2_build_data(true, false, k_gateway_mac, k_victim_mac, k_gateway_mac, 0x0044u,
                                  NET_L2_ETHERTYPE_IPV4, ip, ilen, out, cap);
    TEST_ASSERT_TRUE(fn > 0u);
    return fn;
}

static void test_dns_spoof_flow_restore_and_exit(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: open ch=6 survey=on"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());

    press(AKN_KEY_OK); /* tool: DNS Spoof -> warning */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: tool dns"));
    press(AKN_KEY_OK); /* warning -> channel */
    press(AKN_KEY_OK); /* AP 1 -> DNS setup */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: channel 6 source=survey"));

    /* Edit the default rule: last char 0 -> 1 (192.168.1.51). */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN); /* -> Rules */
    }
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: edit dns rules"));
    press(AKN_KEY_LEFT); /* before the last character */
    press(AKN_KEY_DOWN); /* '0' -> '1' */
    press(AKN_KEY_BACK); /* finish editor */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: rules valid=1 count=1"));

    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_RIGHT);
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: duration 30"));
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start DNS spoof?\""));
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: confirm dns ch=6 rules=1 duration=30000"));
    press(AKN_KEY_BACK); /* cancel */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: start cancelled"));
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());

    press(AKN_KEY_OK); /* dialog again */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_net_attack_is_open());
    TEST_ASSERT_TRUE(ui_port_net_attack_monitor_on());
    TEST_ASSERT_TRUE(ui_port_net_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT8(6, ui_port_net_attack_channel());
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: start dns ch=6 rules=1 duration=30000"));

    publish_tick(0u);
    TEST_ASSERT_EQUAL_UINT(2, ui_port_net_attack_frames()); /* poison pair */

    /* Matching query: spoofed A answer built from the edited rule. */
    uint8_t q[256];
    size_t qn = query_frame("example.test", 0x4242u, 40000u, q, sizeof q);
    ui_port_net_attack_rx_push(q, qn);
    publish_tick(500000u);
    TEST_ASSERT_EQUAL_UINT(3, ui_port_net_attack_frames());
    const uint8_t *fr;
    size_t flen = ui_port_net_attack_frame(2u, &fr);
    net_l2_data_t l2;
    TEST_ASSERT_TRUE(net_l2_parse_data(fr, flen, &l2));
    TEST_ASSERT_TRUE(l2.from_ds);
    TEST_ASSERT_FALSE(l2.to_ds);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_victim_mac, l2.addr1, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_gateway_mac, l2.addr2, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_gateway_mac, l2.addr3, 6);
    net_ipudp_ipv4_t ip;
    TEST_ASSERT_TRUE(net_ipudp_ipv4_parse(l2.payload, l2.payload_len, &ip));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80101u, ip.src);
    TEST_ASSERT_EQUAL_HEX32(0xC0A80164u, ip.dst);
    net_ipudp_udp_t udp;
    TEST_ASSERT_TRUE(net_ipudp_parse(ip.payload, ip.payload_len, ip.src, ip.dst, &udp));
    TEST_ASSERT_EQUAL_UINT16(53, udp.sport);
    TEST_ASSERT_EQUAL_UINT16(40000, udp.dport);
    TEST_ASSERT_EQUAL_UINT16(0x4242u, rd_u16(&udp.payload[0]));
    TEST_ASSERT_EQUAL_UINT16(0x8500u, rd_u16(&udp.payload[2]));
    TEST_ASSERT_EQUAL_UINT16(1, rd_u16(&udp.payload[6]));
    size_t q_end = 12u + 1u + 12u + 1u + 4u; /* hdr + "example.test" + qtype/qclass */
    /* question_end from the parser is more reliable than counting by hand */
    net_dns_query_t parsed;
    TEST_ASSERT_TRUE(net_dns_spoof_parse_query(udp.payload, udp.payload_len, &parsed) == false);
    TEST_ASSERT_EQUAL_size_t(q_end + 16u, udp.payload_len);
    TEST_ASSERT_EQUAL_UINT32(60, rd_u32(&udp.payload[q_end + 6u]));
    TEST_ASSERT_EQUAL_HEX32(0xC0A80133u, rd_u32(&udp.payload[q_end + 12u]));

    /* Unmatched query: no spoofed answer, forwarded with the attacker MAC. */
    size_t on = query_frame("other.test", 0x4343u, 40001u, q, sizeof q);
    ui_port_net_attack_rx_push(q, on);
    publish_tick(700000u);
    TEST_ASSERT_EQUAL_UINT(4, ui_port_net_attack_frames());
    flen = ui_port_net_attack_frame(3u, &fr);
    TEST_ASSERT_TRUE(net_l2_parse_data(fr, flen, &l2));
    TEST_ASSERT_TRUE(l2.to_ds);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_gateway_mac, l2.addr1, 6);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_attacker_mac, l2.addr2, 6);
    TEST_ASSERT_EQUAL_UINT16(0x0044u, l2.seq_ctrl);

    press(AKN_KEY_BACK); /* stop + restore */
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_net_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT(1, ui_port_net_attack_closes());
    TEST_ASSERT_EQUAL_UINT(10, ui_port_net_attack_frames()); /* 2+1+1+6 */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "dnsdhcp: stop reason=user poison=2 restore=6 restore_ok=1 rx=2 dns=1 dns_err=0 "
        "fwd=1 fwd_err=0"));

    press(AKN_KEY_OK);   /* result -> DNS setup */
    press(AKN_KEY_BACK); /* setup -> channel */
    press(AKN_KEY_BACK); /* channel -> warning */
    press(AKN_KEY_BACK); /* warning -> tool */
    press(AKN_KEY_BACK); /* tool -> exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: closed"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    assert_no_identifiers();
}

static void test_dhcp_starve_flow_rate_stop_and_exit(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);

    press(AKN_KEY_DOWN); /* tool -> DHCP Starve */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: tool dhcp"));
    press(AKN_KEY_OK); /* warning -> channel */
    press(AKN_KEY_OK); /* AP 1 -> DHCP setup */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: channel 6 source=survey"));

    press(AKN_KEY_RIGHT); /* rate 10 -> 25 */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: rate 25"));
    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_RIGHT); /* 10 -> 30 s */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: duration 30"));
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start DHCP starve?\""));
    TEST_ASSERT_TRUE(
        ui_port_log_contains("dnsdhcp: confirm dhcp ch=6 rate=25 burst=200 duration=30000"));
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_net_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_net_attack_monitor_on());
    TEST_ASSERT_TRUE(ui_port_net_attack_tick_running());
    TEST_ASSERT_TRUE(
        ui_port_log_contains("dnsdhcp: start dhcp ch=6 rate=25 burst=200 duration=30000"));

    publish_tick(0u);
    TEST_ASSERT_EQUAL_UINT(5, ui_port_net_attack_frames()); /* 25 pps * 200 ms */
    const uint8_t *fr;
    uint8_t macs[10][6];
    size_t seq = 0u;
    for (size_t i = 0u; i < 5u; i++) {
        size_t flen = ui_port_net_attack_frame((unsigned)i, &fr);
        net_l2_data_t l2;
        TEST_ASSERT_TRUE(net_l2_parse_data(fr, flen, &l2));
        TEST_ASSERT_FALSE(l2.to_ds);
        TEST_ASSERT_FALSE(l2.from_ds);
        TEST_ASSERT_EQUAL_UINT8(0xFF, l2.addr1[0]);
        TEST_ASSERT_EQUAL_UINT8(0xFF, l2.addr3[0]);
        TEST_ASSERT_EQUAL_UINT8(0x02, l2.addr2[0] & 0x03u);
        net_ipudp_ipv4_t ip;
        TEST_ASSERT_TRUE(net_ipudp_ipv4_parse(l2.payload, l2.payload_len, &ip));
        TEST_ASSERT_EQUAL_HEX32(0u, ip.src);
        TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, ip.dst);
        net_ipudp_udp_t udp;
        TEST_ASSERT_TRUE(net_ipudp_parse(ip.payload, ip.payload_len, ip.src, ip.dst, &udp));
        TEST_ASSERT_EQUAL_UINT16(68, udp.sport);
        TEST_ASSERT_EQUAL_UINT16(67, udp.dport);
        TEST_ASSERT_EQUAL_UINT8(1, udp.payload[0]);
        TEST_ASSERT_EQUAL_UINT16(0x8000u, rd_u16(&udp.payload[10]));
        TEST_ASSERT_EQUAL_UINT8_ARRAY(l2.addr2, &udp.payload[28], 6);
        TEST_ASSERT_EQUAL_UINT8(0x63, udp.payload[236]);
        TEST_ASSERT_EQUAL_UINT8(53, udp.payload[240]);
        TEST_ASSERT_EQUAL_UINT8(1, udp.payload[242]);
        memcpy(macs[seq], l2.addr2, 6);
        seq++;
    }
    publish_tick(200000u);
    TEST_ASSERT_EQUAL_UINT(10, ui_port_net_attack_frames());
    for (size_t i = 5u; i < 10u; i++) {
        size_t flen = ui_port_net_attack_frame((unsigned)i, &fr);
        net_l2_data_t l2;
        TEST_ASSERT_TRUE(net_l2_parse_data(fr, flen, &l2));
        for (size_t j = 0u; j < seq; j++) {
            TEST_ASSERT_TRUE(memcmp(macs[j], l2.addr2, 6) != 0);
        }
        memcpy(macs[seq], l2.addr2, 6);
        seq++;
    }

    press(AKN_KEY_BACK); /* stop ends traffic */
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_net_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT(1, ui_port_net_attack_closes());
    TEST_ASSERT_TRUE(
        ui_port_log_contains("dnsdhcp: stop reason=user sent=10 err=0 unique=10"));

    press(AKN_KEY_OK);   /* result -> DHCP setup */
    press(AKN_KEY_BACK); /* setup -> channel */
    press(AKN_KEY_BACK); /* channel -> warning */
    press(AKN_KEY_BACK); /* warning -> tool */
    press(AKN_KEY_BACK); /* tool -> exit */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: closed"));
    assert_no_identifiers();
}

static void test_invalid_rules_and_open_failure_and_long_back(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);
    press(AKN_KEY_OK); /* tool DNS */
    press(AKN_KEY_OK); /* warn */
    press(AKN_KEY_OK); /* channel AP1 */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN); /* -> Rules */
    }
    press(AKN_KEY_OK);
    const char *old = "example.test=192.168.1.50";
    const char *alpha = "0123456789abcdefghijklmnopqrstuvwxyz.-_=;";
    for (size_t i = 0u; i < strlen(old); i++) {
        press(AKN_KEY_LEFT);
        press(AKN_KEY_OK);
    }
    for (const char *p = "bad"; *p != '\0'; p++) {
        press(AKN_KEY_RIGHT);
        press(AKN_KEY_DOWN);
        const char *at = strchr(alpha, *p);
        TEST_ASSERT_NOT_NULL(at);
        size_t idx = (size_t)(at - alpha);
        for (size_t k = 0u; k < idx; k++) {
            press(AKN_KEY_DOWN);
        }
    }
    press(AKN_KEY_BACK); /* finish invalid rules */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: rules valid=0 count=0"));
    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: confirm refused: bad rules"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Invalid rules\""));
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    press(AKN_KEY_OK); /* close alert */
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: closed"));

    /* Radio open failure, recovery and long-BACK exit while running. */
    begin(&survey);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    for (int i = 0; i < 7; i++) {
        press(AKN_KEY_DOWN); /* -> Start */
    }
    ui_port_net_attack_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm -> open fails */
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: radio open failed: I/O error"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Radio error\""));
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    TEST_ASSERT_EQUAL_UINT(0, ui_port_net_attack_opens());
    TEST_ASSERT_FALSE(ui_port_net_attack_tick_running());
    press(AKN_KEY_OK); /* close alert */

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
    TEST_ASSERT_TRUE(
        ui_port_log_contains("dnsdhcp: exit restore=6 restore_ok=1 poison=2"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: closed"));
    assert_no_identifiers();
}

static void test_dhcp_tx_failure_stops_error(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);
    press(AKN_KEY_DOWN); /* DHCP tool */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* warn */
    press(AKN_KEY_OK); /* channel AP1 */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_net_attack_is_open());
    ui_port_net_attack_fail_tx(AKN_ERR_IO);
    publish_tick(0u);
    TEST_ASSERT_FALSE(ui_port_net_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_net_attack_tick_running());
    TEST_ASSERT_EQUAL_UINT(0, ui_port_net_attack_frames());
    TEST_ASSERT_EQUAL_UINT(1, ui_port_net_attack_tx_errors());
    TEST_ASSERT_TRUE(
        ui_port_log_contains("dnsdhcp: stop reason=error sent=0 err=1 unique=0"));
    assert_no_identifiers();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_dns_spoof_flow_restore_and_exit);
    RUN_TEST(test_dhcp_starve_flow_rate_stop_and_exit);
    RUN_TEST(test_invalid_rules_and_open_failure_and_long_back);
    RUN_TEST(test_dhcp_tx_failure_stops_error);
    return UNITY_END();
}
