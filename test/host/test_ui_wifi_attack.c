/*
 * test_ui_wifi_attack.c — the real Wi-Fi Deauth/Dissoc app on the host UI
 * test port at the 240x240 panel (TASKS.md AKN-0006, ADR-0057): target list
 * from the survey, setup options, explicit confirmation naming target
 * BSSID/MAC and parameters, running counters and mode label, PMF warning,
 * BACK/user stop, duration end, broadcast on a channel, TX/open error paths,
 * app exit while running closing the radio, and no identifier in the log.
 */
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
#include "ui_port_narrow.h"
#include "ui_port_wifi.h"
#include "ui_port_wifi_attack.h"
#include "unity.h"

extern const akn_app_t app_wifi_attack;
static const akn_app_t *const k_apps[] = {&app_wifi_attack};

static bool s_inited;

static const uint8_t k_bssid1[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_bssid2[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x66};
static const uint8_t k_client1[6] = {0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB};

/* RSN: WPA2-PSK, CCMP, AKM PSK, MFPC+MFPR required. */
static const uint8_t k_rsn_pmf_required[] = {
    48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
    0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0xC0, 0x00,
};

static void add_ap(wifi_survey_t *s, const uint8_t *bssid, const char *ssid, uint8_t ch,
                   const uint8_t *ies, size_t ies_len, uint16_t cap)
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
    f.capability = cap;
    f.ies = ies;
    f.ies_len = ies_len;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(s, &f, -48, 1000000u));
}

static void make_survey(wifi_survey_t *s)
{
    survey_init(s);
    survey_set_channel(s, 6);
    add_ap(s, k_bssid1, "Akn", 6, k_rsn_pmf_required, sizeof k_rsn_pmf_required, 0x0011u);
    add_ap(s, k_bssid2, "OpenLab", 11, NULL, 0u, 0x0001u);
    dot11_frame_t f;
    memset(&f, 0, sizeof f);
    f.type = DOT11_TYPE_MGMT;
    f.subtype = DOT11_MGMT_ASSOC_REQ;
    f.addr1 = k_bssid1;
    f.addr2 = k_client1;
    f.addr3 = k_bssid1;
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(s, &f, -55, 2000000u));
    TEST_ASSERT_EQUAL_UINT16(2, s->ap_count);
    const wifi_ap_t *ap1 = survey_find_ap(s, k_bssid1);
    TEST_ASSERT_NOT_NULL(ap1);
    TEST_ASSERT_EQUAL_UINT8(1, ap1->client_count);
    TEST_ASSERT_EQUAL_MEMORY(k_client1, ap1->clients[0], 6);
    TEST_ASSERT_TRUE(ap1->sec_valid);
    TEST_ASSERT_TRUE(ap1->sec.pmf_required);
}

void setUp(void)
{}

void tearDown(void)
{
    (void)akn_ui_pop_to_root(); /* a failed test leaves no app/dialog running */
}

static void frame(void)
{
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    frame();
}

static void publish_tick(uint64_t now_us)
{
    hal_host_set_now_us(now_us);
    const akn_event_t tick = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&tick));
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
    ui_port_wifi_attack_reset();
    ui_port_wifi_set_survey(survey);
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("deauth"));
    frame();
}

static void assert_no_identifiers(void)
{
    for (size_t i = 0; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "00:11:22"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "66:77:88"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "Akn"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "OpenLab"), line);
    }
}

static void assert_frame(const uint8_t *want, size_t len)
{
    TEST_ASSERT_EQUAL_size_t(len, ui_port_wifi_attack_last_len());
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, ui_port_wifi_attack_last_frame(), len);
}

static void test_targeted_disassoc_run_and_user_stop(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);

    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());
    ui_port_narrow_assert_inside("target", true);
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "Select target",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "AP 1 Akn ch=6",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 42,
                               "00:11:22:33:44:55 pmf=required", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 52, "clients=1",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 62,
                               "AP 2 OpenLab ch=11", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 72,
                               "00:11:22:33:44:66 pmf=absent", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 92, "Broadcast ch=6",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 228,
                               "WPA3/802.11w PMF blocks deauth", AKN_THEME_FG, AKN_THEME_BG);

    press(AKN_KEY_OK); /* AP 1 -> setup */
    ui_port_narrow_assert_inside("setup", true);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "AP 1", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Client", "broadcast", false, false);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "6", false, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Mode", "deauth", false, false);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Reason", "7", false, false);
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Interval", "250ms", false, false);
    ui_port_narrow_assert_row("setup", 6, AKN_THEME_TEXT_X, "Duration", "5s", false, false);
    ui_port_narrow_assert_row("setup", 7, AKN_THEME_TEXT_X, "Start attack", "OK", false, false);
    ui_port_narrow_assert_text("setup", &gfx_font_mono10, AKN_THEME_TEXT_X, 228,
                               "WPA3/802.11w PMF blocks deauth", AKN_THEME_FG, AKN_THEME_BG);

    press(AKN_KEY_DOWN); /* Client */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Client", "client 1", true, false);
    press(AKN_KEY_DOWN); /* Channel (fixed for an AP) */
    press(AKN_KEY_LEFT);
    press(AKN_KEY_DOWN); /* Mode */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Mode", "disassoc", true, false);
    press(AKN_KEY_DOWN); /* Reason */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Reason", "8", true, false);
    press(AKN_KEY_DOWN); /* Interval */
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Interval", "100ms", true, false);
    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 6, AKN_THEME_TEXT_X, "Duration", "10s", true, false);
    press(AKN_KEY_DOWN); /* Start attack */
    press(AKN_KEY_OK);

    ui_port_narrow_assert_dialog(
        "confirm", "Start disassoc?",
        "BSSID 00:11:22:33:44:55\nClient 66:77:88:99:aa:bb\n"
        "disassoc r8 100ms 10s\nWPA3/802.11w PMF blocks deauth",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK); /* explicit confirmation */

    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_EQUAL_UINT8(6, ui_port_wifi_attack_channel());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_opens());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(0, ui_port_wifi_attack_tx_count());
    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "MODE DISASSOC",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "TARGET CLIENT ch=6", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "BSSID 00:11:22:33:44:55", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "CLIENT 66:77:88:99:aa:bb", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "ch=6 reason=8 interval=100ms", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "sent 0 elapsed=0.0s rem=10.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "TX ok: 0  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 104, "BACK stops now",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 204,
                               "for phones pick AP + client,", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 216,
                               "not broadcast", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 228,
                               "WPA3/802.11w PMF blocks deauth", AKN_THEME_FG, AKN_THEME_BG);

    /* One frame at the start of the run, one every 100 ms, never inside. */
    publish_tick(100000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    static const uint8_t want_disassoc[26] = {
        0xA0, 0x00, 0x00, 0x00, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
        0x00, 0x00, 0x08, 0x00,
    };
    assert_frame(want_disassoc, sizeof want_disassoc);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "sent 1 elapsed=0.1s rem=9.9s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "TX ok: 1  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    publish_tick(150000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    publish_tick(200000u);
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_attack_tx_count());
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "sent 2 elapsed=0.2s rem=9.8s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "TX ok: 2  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* BACK stops immediately and returns the radio to a safe state. */
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_closes());
    ui_port_narrow_assert_inside("stopped", true);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "MODE DISASSOC",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "STOPPED: user",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "sent 2 elapsed=0.2s rem=9.8s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "TX ok: 2  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "reason=8 interval=100ms", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 116,
                               "OK/BACK: setup", AKN_THEME_FG, AKN_THEME_BG);
    TEST_ASSERT_TRUE(ui_port_log_contains("deauth: stop reason=user sent=2 elapsed=200 remaining=9800"));

    /* No transmission after stop, even if a late tick arrives. */
    publish_tick(300000u);
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_attack_tx_count());

    press(AKN_KEY_BACK); /* stopped -> setup (the Start row is still selected) */
    ui_port_narrow_assert_row("setup", 7, AKN_THEME_TEXT_X, "Start attack", "OK", true, false);
    press(AKN_KEY_BACK); /* setup -> target */
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "Select target",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* target -> launcher (on_stop) */
    TEST_ASSERT_TRUE(ui_port_log_contains("deauth: closed"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops()); /* scan was already stopped for TX */
    assert_no_identifiers();
}

static void test_broadcast_on_channel_and_duration_end(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);

    press(AKN_KEY_DOWN); /* AP 2 */
    press(AKN_KEY_DOWN); /* Broadcast */
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 92, "Broadcast ch=6",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    press(AKN_KEY_RIGHT); /* channel 7 */
    ui_port_narrow_assert_text("target", &gfx_font_mono10, AKN_THEME_TEXT_X, 92, "Broadcast ch=7",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    press(AKN_KEY_OK);

    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Target", "broadcast", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Client", "broadcast", false, false);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "7", false, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Mode", "deauth", false, false);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Reason", "7", false, false);
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Interval", "250ms", false, false);
    ui_port_narrow_assert_row("setup", 6, AKN_THEME_TEXT_X, "Duration", "5s", false, false);

    for (int i = 0; i < 7; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm_bcast", "Start deauth?",
        "Target broadcast ch=7\nClient broadcast\n"
        "deauth r7 250ms 5s\nWPA3/802.11w PMF blocks deauth",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    TEST_ASSERT_EQUAL_UINT8(7, ui_port_wifi_attack_channel());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    ui_port_narrow_assert_text("running_bcast", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE DEAUTH", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running_bcast", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "TARGET BROADCAST ch=7", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running_bcast", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "BSSID broadcast", AKN_THEME_FG, AKN_THEME_BG);

    publish_tick(0u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    static const uint8_t want_bcast[26] = {
        0xC0, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x00, 0x07, 0x00,
    };
    assert_frame(want_bcast, sizeof want_bcast);
    ui_port_narrow_assert_text("running_bcast", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "sent 1 elapsed=0.0s rem=5.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running_bcast", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "TX ok: 1  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Duration end: done at 5 s, the radio closes and no further tick sends. */
    publish_tick(5000000u);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_closes());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    ui_port_narrow_assert_text("done", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "STOPPED: done",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("done", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "sent 1 elapsed=5.0s rem=0.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("done", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "TX ok: 1  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    TEST_ASSERT_TRUE(ui_port_log_contains("deauth: stop reason=done sent=1 elapsed=5000 remaining=0"));
    publish_tick(6000000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());

    press(AKN_KEY_BACK); /* stopped -> setup */
    press(AKN_KEY_BACK); /* setup -> target */
    press(AKN_KEY_BACK); /* target -> launcher */
    assert_no_identifiers();
}

static void test_error_paths_and_exit_while_running(void)
{
    wifi_survey_t survey;
    make_survey(&survey);
    begin(&survey);

    press(AKN_KEY_OK); /* AP 1 -> setup */
    for (int i = 0; i < 7; i++) {
        press(AKN_KEY_DOWN);
    }
    ui_port_wifi_attack_fail_tx(AKN_ERR_IO);
    press(AKN_KEY_OK); /* confirm dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    publish_tick(0u); /* TX fails -> stopped(error), radio closed */
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_closes());
    TEST_ASSERT_EQUAL_INT(0, ui_port_wifi_attack_tx_count());
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "STOPPED: error",
                               AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "sent 0 elapsed=0.0s rem=5.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "TX ok: 0  err: 1", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 128,
                               "TX failing: I/O error", AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 140,
                               "(radio mode/policy)", AKN_THEME_ERROR, AKN_THEME_BG);

    /* Radio open failure: alert naming the reason, nothing runs, setup stays. */
    press(AKN_KEY_BACK); /* stopped -> setup */
    ui_port_wifi_attack_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK); /* start row */
    press(AKN_KEY_OK); /* confirm */
    ui_port_narrow_assert_dialog("open_fail", "Radio error",
                                 "radio error: I/O error", "OK: close");
    press(AKN_KEY_OK); /* close alert */
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_opens()); /* the earlier run's open */
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    ui_port_narrow_assert_row("setup", 7, AKN_THEME_TEXT_X, "Start attack", "OK", true, false);

    /* Recovery, then exit the app while running: on_stop stops and closes. */
    ui_port_wifi_attack_fail_open(AKN_OK);
    ui_port_wifi_attack_fail_tx(AKN_OK);
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    publish_tick(0u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    ui_port_key(AKN_KEY_BACK, AKN_KEY_LONG); /* long-BACK unwinds to the launcher */
    frame();
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_attack_closes());
    TEST_ASSERT_TRUE(ui_port_log_contains("deauth: closed"));
    TEST_ASSERT_TRUE(ui_port_log_contains("deauth: stop reason=user sent=1"));
    assert_no_identifiers();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_targeted_disassoc_run_and_user_stop);
    RUN_TEST(test_broadcast_on_channel_and_duration_end);
    RUN_TEST(test_error_paths_and_exit_while_running);
    return UNITY_END();
}
