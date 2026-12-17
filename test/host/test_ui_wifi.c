/*
 * test_ui_wifi.c — the real Wi-Fi/BLE app on the host UI test port at the kit's
 * 240x240 panel (TASKS.md AKN-0005, ADR-0056): AP list renders SSID/BSSID/
 * channel/RSSI/band/PHY/first-last seen, the AP detail shows the security
 * summary and careful findings, the history screen draws the channel/RSSI bars,
 * the BLE device view is kept, the survey saves to the in-memory card, reads
 * back and matches, and no identifier reaches the console log.
 */
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "dot11_frame.h"
#include "history_core.h"
#include "survey.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "ui_port_wifi.h"
#include "unity.h"

extern const akn_app_t app_wifi;
static const akn_app_t *const k_apps[] = {&app_wifi};

void setUp(void)
{}
void tearDown(void)
{}

static void frame(void)
{
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    frame();
}

static void launch(void)
{
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("wifi"));
    frame();
}

static void close_alert(void)
{
    press(AKN_KEY_OK);
}

static void assert_no_identifiers(void)
{
    for (size_t i = 0; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "00:11:22"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "00:11:22"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "55:44:33"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "Akn"), line);
        TEST_ASSERT_NULL_MESSAGE(strstr(line, "OpenLab"), line);
    }
}

/* A beacon with the given IEs appended after SSID/rates/DS. */
static void make_survey(wifi_survey_t *s, wifi_capture_t *c, wifi_history_t *h)
{
    static const uint8_t ap1[] = {
        0x80, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
        0x00, 0x10,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x64, 0x00,
        0x11, 0x00, /* Privacy */
        0x00, 0x03, 'A', 'k', 'n',
        0x01, 0x04, 0x8C, 0x98, 0xB0, 0x48, /* OFDM rates -> 11g */
        0x03, 0x01, 0x06,
        48, 20, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00,
        0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x00, 0x00,
        221, 19, 0x00, 0x50, 0xF2, 0x04,
        0x10, 0x4A, 0x00, 0x01, 0x10,
        0x10, 0x44, 0x00, 0x01, 0x02,
        0x10, 0x57, 0x00, 0x01, 0x00,
    };
    static const uint8_t ap2[] = {
        0x80, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x66,
        0x00, 0x11, 0x22, 0x33, 0x44, 0x66,
        0x00, 0x10,
        0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00,
        0x64, 0x00,
        0x01, 0x00, /* open */
        0x00, 0x07, 'O', 'p', 'e', 'n', 'L', 'a', 'b',
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96, /* basic rates -> 11b */
        0x03, 0x01, 0x0B,
    };
    survey_init(s);
    survey_set_channel(s, 6);
    dot11_frame_t f;
    TEST_ASSERT_EQUAL(AKN_OK, dot11_parse(ap1, sizeof ap1, &f));
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(s, &f, -60, 1000000u));
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(s, &f, -47, 3000000u));
    TEST_ASSERT_EQUAL(AKN_OK, dot11_parse(ap2, sizeof ap2, &f));
    TEST_ASSERT_EQUAL(AKN_OK, survey_add_at(s, &f, -72, 2000000u));
    TEST_ASSERT_EQUAL_UINT16(2, s->ap_count);

    capture_init(c);
    wifi_capture_rec_t r;
    memset(&r, 0, sizeof r);
    r.channel = 6;
    r.type = 0;
    r.subtype = 8;
    r.rssi = -47;
    memcpy(r.bssid, s->aps[0].bssid, 6);
    r.seq = 256;
    capture_push(c, &r);
    memset(&r, 0, sizeof r);
    r.channel = 11;
    r.type = 0;
    r.subtype = 8;
    r.rssi = -72;
    memcpy(r.bssid, s->aps[1].bssid, 6);
    r.seq = 300;
    capture_push(c, &r);

    wifi_history_init(h, 1u, 250000u);
    wifi_history_on_frame(h, 100000u, -50);
    TEST_ASSERT_TRUE(wifi_history_advance(h, 250000u));
    wifi_history_on_frame(h, 300000u, -65);
    TEST_ASSERT_TRUE(wifi_history_advance(h, 500000u));
    wifi_history_on_frame(h, 600000u, -40);
    TEST_ASSERT_TRUE(wifi_history_advance(h, 750000u));
    TEST_ASSERT_EQUAL_UINT32(3u, wifi_history_len(h));
    TEST_ASSERT_EQUAL_UINT8(4u, wifi_history_channel(h));
}

static void test_wifi_app_240x240(void)
{
    hal_host_set_now_us(0);
    ui_port_narrow_begin();
    ui_port_wifi_reset();
    ui_port_ble_reset();
    ui_port_storage_clear_files();
    ui_port_worker_inline(true);
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));

    wifi_survey_t s;
    wifi_capture_t c;
    wifi_history_t h;
    make_survey(&s, &c, &h);
    ui_port_wifi_set_survey(&s);
    ui_port_wifi_set_capture(&c);
    ui_port_wifi_set_history(&h);

    ble_svc_t ble;
    memset(&ble, 0, sizeof ble);
    const uint8_t da[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    memcpy(ble.dev[0].addr, da, 6);
    ble.dev[0].addr_type = 1;
    ble.dev[0].rssi_last = -55;
    memcpy(ble.dev[0].name, "Akn", 3);
    ble.dev[0].name_len = 3;
    ble.count = 1;
    ble.reports = 1;
    ui_port_ble_set_devices(&ble);

    ui_port_reset_records();
    launch();
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: survey wifi=scan aps=2 ble=scan devices=1"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());
    TEST_ASSERT_EQUAL_INT(1, ui_port_ble_starts());
    ui_port_narrow_assert_inside("wifi_home", true);
    ui_port_narrow_assert_row("wifi_home", 1, AKN_THEME_TEXT_X, "APs", "2", false, false);
    ui_port_narrow_assert_row("wifi_home", 2, AKN_THEME_TEXT_X, "Frames", "3", false, false);
    ui_port_narrow_assert_row("wifi_home", 4, AKN_THEME_TEXT_X, "Devices", "1", false, false);

    /* Home: APs (row 1). */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: list aps n=2"));
    ui_port_narrow_assert_inside("ap_list", true);
    ui_port_narrow_assert_text("ap_list", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H, "Akn ch=6 rssi=-47", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("ap_list", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 10, "00:11:22:33:44:55 2.4GHz 11g",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("ap_list", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 20, "first=1s last=3s", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("ap_list", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 30, "OpenLab ch=11 rssi=-72",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_list", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 40, "00:11:22:33:44:66 2.4GHz 11b",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_list", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 50, "first=2s last=2s",
                               AKN_THEME_FG, AKN_THEME_BG);

    /* AP 2 detail: open network, honest wording. */
    press(AKN_KEY_DOWN);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=1 \"AP 2\""));
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: detail ap 2 ch=11 t=0/8 rssi=-72 seq=300"));
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "wifi: audit ap 2 security=open cipher=none akm=none pmf=n/a wps=absent open=1 wep=0"));
    ui_port_narrow_assert_inside("ap_detail_open", true);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4, "SSID OpenLab", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 12, "BSSID 00:11:22:33:44:66",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 24, "ch11 2.4GHz 11b -72dBm",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 36, "first=2s last=2s frames=1",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 52, "security=open",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 64, "cipher=none akm=none",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 76,
                               "pmf=n/a wps=absent open=1 wep=0", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 88, "findings:", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_open", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 100,
                               "open (no privacy bit, no RSN/WPA IE)", AKN_THEME_FG,
                               AKN_THEME_BG);
    press(AKN_KEY_BACK); /* detail -> AP list */

    /* AP 1 detail: WPA2-PSK/CCMP + PMF absent + WPS enabled findings. */
    press(AKN_KEY_UP);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: detail ap 1 ch=6 t=0/8 rssi=-47 seq=256"));
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "wifi: audit ap 1 security=WPA2-PSK cipher=CCMP akm=PSK pmf=absent wps=enabled "
        "open=0 wep=0"));
    ui_port_narrow_assert_inside("ap_detail_wpa2", true);
    ui_port_narrow_assert_text("ap_detail_wpa2", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 52, "security=WPA2-PSK",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_wpa2", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 64, "cipher=CCMP akm=PSK",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("ap_detail_wpa2", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4 + 76,
                               "pmf=absent wps=enabled open=0 wep=0", AKN_THEME_FG,
                               AKN_THEME_BG);
    press(AKN_KEY_BACK); /* detail -> AP list */
    press(AKN_KEY_BACK); /* AP list -> home */

    /* History graph: three completed windows (ch 1, 2, 3), current ch 4. */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: history n=3 ch=4"));
    ui_port_narrow_assert_inside("history", true);
    ui_port_narrow_assert_text("history", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 4, "History n=3 ch=4", AKN_THEME_FG,
                               AKN_THEME_BG);
    /* Bars: ch1 -50 dBm (odd -> accent), ch2 -65 (even -> active), ch3 -40 (accent). */
    TEST_ASSERT_EQUAL_HEX16(AKN_THEME_ACCENT, ui_port_pixel(AKN_THEME_TEXT_X + 2, 169));
    TEST_ASSERT_EQUAL_HEX16(AKN_THEME_ACTIVE, ui_port_pixel(AKN_THEME_TEXT_X + 9, 169));
    TEST_ASSERT_EQUAL_HEX16(AKN_THEME_ACCENT, ui_port_pixel(AKN_THEME_TEXT_X + 16, 169));
    ui_port_narrow_assert_text("history", &gfx_font_mono10, AKN_THEME_TEXT_X,
                               AKN_THEME_STATUSBAR_H + 22 + 132 + 4, "old ch1 new ch3 dwell 250ms",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* history -> home */

    /* BLE devices remain: 2 ups to Devices (row 4 from History row 6). */
    press(AKN_KEY_UP);
    press(AKN_KEY_UP);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: list devices n=1"));
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: detail dev 1 type=1 rssi=-55 name_len=3"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Device 1\""));
    close_alert();
    press(AKN_KEY_BACK); /* devices -> home */

    /* Save: refused without a card, then written, read back, parsed and matched. */
    assert_no_identifiers();
    press(AKN_KEY_DOWN); /* row 5 Save to card */
    ui_port_storage_set(AKN_STORAGE_ABSENT, 0, 0);
    frame();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: capture refused (no card)"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"No card\""));
    close_alert();

    ui_port_storage_clear_files();
    ui_port_storage_set_text_max(8192);
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    frame();
    ui_port_reset_records();
    press(AKN_KEY_OK); /* confirm dialog */
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Save survey\""));
    press(AKN_KEY_OK); /* confirm */
    frame();           /* deliver the worker's notification */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "wifi: capture saved wifi_0001.txt "));
    TEST_ASSERT_TRUE(ui_port_log_contains("read back match"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Survey saved\""));
    const char *saved = ui_port_storage_file_in(AKN_DIR_LOGS, "wifi_0001.txt");
    TEST_ASSERT_NOT_NULL(saved);
    TEST_ASSERT_NOT_NULL(strstr(saved, "# akn-one wifi survey v2\n"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "ap=00:11:22:33:44:55 ssid=416b6e "));
    TEST_ASSERT_NOT_NULL(strstr(saved, "sec=00:11:22:33:44:55 label=WPA2-PSK"));
    TEST_ASSERT_NOT_NULL(strstr(saved, "wps=enabled"));
    close_alert();

    assert_no_identifiers();
    press(AKN_KEY_BACK); /* leave the app */
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    TEST_ASSERT_EQUAL_INT(1, ui_port_ble_stops());
    TEST_ASSERT_TRUE(ui_port_log_contains("wifi: scan stopped"));
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop wifi"));
    assert_no_identifiers();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_wifi_app_240x240);
    return UNITY_END();
}
