/*
 * test_ui_narrow_dnsdhcp.c — the Net: DNS/DHCP app on the 240x240 panel
 * (TASKS.md AKN-0023, ADR-0072): tool menu, both warnings, channel picker,
 * DNS setup/rules editor/confirm/running/result, DHCP setup/confirm/running/
 * result with the honest pool note, all drawn whole inside the panel.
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
#include "survey.h"
#include "ui_port.h"
#include "ui_port_net_attack.h"
#include "ui_port_narrow.h"
#include "ui_port_wifi.h"
#include "unity.h"

extern const akn_app_t app_net_dnsdhcp;
static const akn_app_t *const k_apps[] = {&app_net_dnsdhcp};
static bool s_inited;

#define X      AKN_THEME_TEXT_X
#define MONO10 (&gfx_font_mono10)

static const uint8_t k_bssid1[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};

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
        ui_port_narrow_begin();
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

void setUp(void)
{}
void tearDown(void)
{
    (void)akn_ui_pop_to_root();
    frame();
}

static void test_narrow_tool_dns_and_dhcp_screens(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);

    ui_port_narrow_assert_inside("tool", true);
    ui_port_narrow_assert_text("tool", MONO10, X, 20, "Select tool", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("tool", MONO10, X, 32, "DNS Spoof (MITM)", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("tool", MONO10, X, 42, "ARP poison + spoofed A", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("tool", MONO10, X, 62, "DHCP Starve", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("tool", MONO10, X, 72, "bounded DISCOVER flood", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("tool", MONO10, X, 228, "OK: select  BACK: exit", AKN_THEME_FG,
                               AKN_THEME_BG);

    press(AKN_KEY_OK); /* DNS warning */
    ui_port_narrow_assert_inside("warn_dns", true);
    ui_port_narrow_assert_text("warn_dns", MONO10, X, 20, "DNS spoof (raw 802.11 L2)",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("warn_dns", MONO10, X, 34, "authorised lab network only",
                               AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("warn_dns", MONO10, X, 62, "Poison + forward + A record.",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("warn_dns", MONO10, X, 104, "OK: accept   BACK: exit",
                               AKN_THEME_ACCENT, AKN_THEME_BG);

    press(AKN_KEY_OK); /* channel */
    ui_port_narrow_assert_inside("channel", true);
    ui_port_narrow_assert_text("channel", MONO10, X, 20, "Select channel", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    press(AKN_KEY_OK); /* AP 1 -> DNS setup */
    ui_port_narrow_assert_inside("dns_setup", true);
    ui_port_narrow_assert_row("dns_setup", 0, X, "Vict IP", "192.168.1.100", true, false);
    ui_port_narrow_assert_row("dns_setup", 5, X, "Rules", "1 rule", false, false);
    ui_port_narrow_assert_row("dns_setup", 6, X, "Duration", "10s", false, false);
    ui_port_narrow_assert_row("dns_setup", 7, X, "Start", "OK", false, false);

    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* rules editor */
    ui_port_narrow_assert_inside("rules_editor", true);
    ui_port_narrow_assert_text("rules_editor", MONO10, X, 20, "DNS rules (a=b;c=d)",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("rules_editor", MONO10, X, 34, "2.168.1.50[_]", AKN_THEME_FG,
                               AKN_THEME_BG);
    press(AKN_KEY_BACK); /* finish editor, back on Rules row */
    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("dns_setup", 6, X, "Duration", "30s", true, false);
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("confirm_dns", "Start DNS spoof?",
                                 "ch=6 dns 30s rules=1\n"
                                 "192.168.1.100 aa:bb:cc:dd:ee:01\n"
                                 "192.168.1.1 00:11:22:33:44:55\n"
                                 "authorised lab network only",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* confirm -> running */
    ui_port_narrow_assert_inside("dns_running", true);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 20, "DNS SPOOF (MITM)",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 32, "ch=6 rules=1 dur=30s",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 44, "Poison + spoofed A replies",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 56, "poison sent 0  err 0",
                               AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 68, "RX 0  DNS ans 0  err 0",
                               AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 80, "fwd 0  fwd err 0", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 92, "elapsed 0.0s  rem 30.0s",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 228, "BACK stops and restores",
                               AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(0u);
    ui_port_narrow_assert_text("dns_running", MONO10, X, 56, "poison sent 2  err 0",
                               AKN_THEME_ACTIVE, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* stop -> result */
    ui_port_narrow_assert_inside("dns_result", true);
    ui_port_narrow_assert_text("dns_result", MONO10, X, 20, "DNS SPOOF (MITM)",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_result", MONO10, X, 32, "STOPPED: user", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_result", MONO10, X, 44, "restore: ok", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_result", MONO10, X, 56, "poison sent 2 err 0",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_result", MONO10, X, 68, "restore sent 6 err 0",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_result", MONO10, X, 80, "RX 0  DNS ans 0  err 0",
                               AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("dns_result", MONO10, X, 228, "OK/BACK: setup", AKN_THEME_FG,
                               AKN_THEME_BG);

    /* Back to the tool menu, choose DHCP Starve. */
    press(AKN_KEY_OK);   /* result -> DNS setup */
    press(AKN_KEY_BACK); /* setup -> channel */
    press(AKN_KEY_BACK); /* channel -> warning */
    press(AKN_KEY_BACK); /* warning -> tool */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("warn_dhcp", true);
    ui_port_narrow_assert_text("warn_dhcp", MONO10, X, 20, "DHCP starve (raw 802.11 L2)",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("warn_dhcp", MONO10, X, 34, "authorised lab network only",
                               AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("warn_dhcp", MONO10, X, 62, "Broadcast DHCPDISCOVER flood.",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK); /* warning -> channel */
    press(AKN_KEY_OK); /* AP 1 -> DHCP setup */
    ui_port_narrow_assert_inside("dhcp_setup", true);
    ui_port_narrow_assert_row("dhcp_setup", 0, X, "Rate", "10/s", true, false);
    ui_port_narrow_assert_row("dhcp_setup", 1, X, "Duration", "10s", false, false);
    ui_port_narrow_assert_row("dhcp_setup", 2, X, "Start", "OK", false, false);
    ui_port_narrow_assert_text("dhcp_setup", MONO10, X, 96, "Broadcast DHCPDISCOVER",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_setup", MONO10, X, 108, "No rogue DHCP server",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("confirm_dhcp", "Start DHCP starve?",
                                 "ch=6 rate=10/s 10s\nbroadcast DHCPDISCOVER\n"
                                 "authorised lab network only",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* confirm -> running */
    ui_port_narrow_assert_inside("dhcp_running", true);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 20, "DHCP STARVE", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 32, "ch=6 rate=10/s dur=10s",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 44, "Broadcast DHCPDISCOVER",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 56, "sent 0  err 0", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 68, "unique MACs 0", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 80, "elapsed 0.0s  rem 10.0s",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 228, "BACK stops", AKN_THEME_FG,
                               AKN_THEME_BG);
    publish_tick(0u);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 56, "sent 2  err 0", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_running", MONO10, X, 68, "unique MACs 2", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    press(AKN_KEY_BACK); /* stop -> result */
    ui_port_narrow_assert_inside("dhcp_result", true);
    ui_port_narrow_assert_text("dhcp_result", MONO10, X, 20, "DHCP STARVE", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_result", MONO10, X, 32, "STOPPED: user", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_result", MONO10, X, 44, "sent 2  err 0", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_result", MONO10, X, 56, "unique MACs 2", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_result", MONO10, X, 68, "pool may stay full after stop",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_result", MONO10, X, 80, "wait or restart lab DHCP",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("dhcp_result", MONO10, X, 228, "OK/BACK: setup", AKN_THEME_FG,
                               AKN_THEME_BG);

    /* Exit through the tool menu. */
    press(AKN_KEY_OK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("dnsdhcp: closed"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_narrow_tool_dns_and_dhcp_screens);
    return UNITY_END();
}
