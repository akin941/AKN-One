/*
 * test_ui_narrow_arp_spoof.c — the Net: ARP Spoof app on the 240x240 panel
 * (TASKS.md AKN-0022, ADR-0071): warning, channel picker, setup rows,
 * editor, confirmation dialog, forward and poison-only running screens,
 * result with restore status and footer, all drawn whole inside the panel.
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

extern const akn_app_t app_net_attack;
static const akn_app_t *const k_apps[] = {&app_net_attack};
static bool s_inited;

#define X      AKN_THEME_TEXT_X
#define MONO10 (&gfx_font_mono10)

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
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("arpspoof"));
    frame();
}

void setUp(void)
{}
void tearDown(void)
{
    (void)akn_ui_pop_to_root();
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
    }
}

static void test_narrow_warn_channel_setup_editor_forward_and_result(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);

    ui_port_narrow_assert_inside("warn", true);
    ui_port_narrow_assert_text("warn", MONO10, X, 20, "ARP spoof (raw 802.11 L2)", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("warn", MONO10, X, 34, "authorised lab network only",
                               AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("warn", MONO10, X, 48, "Owned lab AP/devices only.", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("warn", MONO10, X, 62, "No stealth: frames are visible.",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("warn", MONO10, X, 76, "No autorun: confirmed start.", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("warn", MONO10, X, 90, "BACK stops and restores.", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("warn", MONO10, X, 104, "OK: accept   BACK: exit", AKN_THEME_ACCENT,
                               AKN_THEME_BG);

    press(AKN_KEY_OK); /* warn -> channel */
    ui_port_narrow_assert_inside("channel", true);
    ui_port_narrow_assert_text("channel", MONO10, X, 20, "Select channel", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 32, "AP 1 Akn ch=6", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 42, "00:11:22:33:44:55", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 52, "channel 6", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 62, "AP 2 OpenLab ch=11", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 72, "00:11:22:33:44:66", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 82, "channel 11", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 92, "Manual ch=6", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 102, "LEFT/RIGHT changes", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("channel", MONO10, X, 228, "OK: select  BACK: warning", AKN_THEME_FG,
                               AKN_THEME_BG);

    press(AKN_KEY_OK); /* AP 1 -> setup */
    ui_port_narrow_assert_inside("setup", true);
    ui_port_narrow_assert_row("setup", 0, X, "Vict IP", "192.168.1.100", true, false);
    ui_port_narrow_assert_row("setup", 1, X, "Vict MAC", "aa:bb:cc:dd:ee:01", false, false);
    ui_port_narrow_assert_row("setup", 2, X, "Gw IP", "192.168.1.1", false, false);
    ui_port_narrow_assert_row("setup", 3, X, "Gw MAC", "00:11:22:33:44:55", false, false);
    ui_port_narrow_assert_row("setup", 4, X, "Atk MAC", "02:00:00:00:00:01", false, false);
    ui_port_narrow_assert_row("setup", 5, X, "Mode", "poison", false, false);
    ui_port_narrow_assert_row("setup", 6, X, "Interval", "1s", false, false);
    ui_port_narrow_assert_row("setup", 7, X, "Duration", "10s", false, false);
    ui_port_narrow_assert_row("setup", 8, X, "Start", "OK", false, false);

    press(AKN_KEY_OK); /* edit victim IP */
    ui_port_narrow_assert_inside("editor", true);
    ui_port_narrow_assert_text("editor", MONO10, X, 20, "Victim IP", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", MONO10, X, 34, ".168.1.100[_]", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", MONO10, X, 50, "len 13/15", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", MONO10, X, 216, "OK add/del BACK done", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", MONO10, X, 228, "UP/DN char LEFT/RT pos", AKN_THEME_FG,
                               AKN_THEME_BG);
    press(AKN_KEY_BACK); /* finish editor */

    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN); /* -> Mode */
    }
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 5, X, "Mode", "forward", true, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT); /* interval 2 s */
    ui_port_narrow_assert_row("setup", 6, X, "Interval", "2s", true, false);

    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_DOWN); /* Start */
    press(AKN_KEY_OK);   /* confirmation dialog */
    ui_port_narrow_assert_dialog("confirm", "Start ARP spoof?",
                                 "ch=6 forward 2s/10s\n"
                                 "192.168.1.100 aa:bb:cc:dd:ee:01\n"
                                 "192.168.1.1 00:11:22:33:44:55\n"
                                 "authorised lab network only",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* confirm */

    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", MONO10, X, 20, "MODE FORWARD", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", MONO10, X, 32, "ch=6 forward 2s/10s", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", MONO10, X, 44, "FORWARD: victim -> gateway", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", MONO10, X, 56, "poison sent 0  err 0", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", MONO10, X, 68, "RX 0  fwd 0  err 0", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", MONO10, X, 80, "elapsed 0.0s  rem 10.0s", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("running", MONO10, X, 228, "BACK stops and restores", AKN_THEME_FG,
                               AKN_THEME_BG);

    publish_tick(0u);
    ui_port_narrow_assert_text("running", MONO10, X, 56, "poison sent 2  err 0", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    publish_tick(500000u);
    ui_port_narrow_assert_text("running", MONO10, X, 80, "elapsed 0.5s  rem 9.5s", AKN_THEME_FG,
                               AKN_THEME_BG);

    press(AKN_KEY_BACK); /* stop -> restore -> result */
    ui_port_narrow_assert_inside("result", true);
    ui_port_narrow_assert_text("result", MONO10, X, 20, "MODE FORWARD", AKN_THEME_ACCENT,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("result", MONO10, X, 32, "STOPPED: user", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("result", MONO10, X, 44, "restore: ok", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("result", MONO10, X, 56, "poison sent 2 err 0", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("result", MONO10, X, 68, "restore sent 6 err 0", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("result", MONO10, X, 80, "RX 0  fwd 0  err 0", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("result", MONO10, X, 228, "OK/BACK: setup", AKN_THEME_FG,
                               AKN_THEME_BG);

    press(AKN_KEY_OK);   /* result -> setup */
    press(AKN_KEY_BACK); /* setup -> channel */
    press(AKN_KEY_BACK); /* channel -> warn */
    press(AKN_KEY_BACK); /* exit */
    assert_no_identifiers();
}

static void test_narrow_poison_only_running_label(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);
    press(AKN_KEY_OK); /* warn */
    press(AKN_KEY_OK); /* AP 1 */
    for (int i = 0; i < 8; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    ui_port_narrow_assert_inside("running_poison", true);
    ui_port_narrow_assert_text("running_poison", MONO10, X, 20, "MODE POISON ONLY",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running_poison", MONO10, X, 32, "ch=6 poison-only 1s/10s",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running_poison", MONO10, X, 44, "POISON ONLY: traffic disrupted",
                               AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(0u);
    ui_port_narrow_assert_text("running_poison", MONO10, X, 56, "poison sent 2  err 0",
                               AKN_THEME_ACTIVE, AKN_THEME_BG);
    press(AKN_KEY_BACK);
    ui_port_narrow_assert_text("result_poison", MONO10, X, 44, "restore: ok", AKN_THEME_ACTIVE,
                               AKN_THEME_BG);
    assert_no_identifiers();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_narrow_warn_channel_setup_editor_forward_and_result);
    RUN_TEST(test_narrow_poison_only_running_label);
    return UNITY_END();
}
