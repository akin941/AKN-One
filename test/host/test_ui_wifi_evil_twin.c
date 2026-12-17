/*
 * test_ui_wifi_evil_twin.c — the real Wi-Fi Evil Twin + Captive Portal app on
 * the host UI test port at the 240x240 panel (TASKS.md AKN-0008, ADR-0059):
 * survey/manual SSID setup, channel/security/password/template, explicit
 * confirmation with the single-radio warning, running clients/captures/portal
 * address, capture files, storage error display, BACK stop and app exit.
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
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "ui_port_wifi.h"
#include "ui_port_wifi_ap.h"
#include "unity.h"

extern const akn_app_t app_wifi_evil_twin;
static const akn_app_t *const k_apps[] = {&app_wifi_evil_twin};
static bool s_inited;

void setUp(void) {}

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
}

static void publish_tick(uint64_t now_us)
{
    hal_host_set_now_us(now_us);
    const akn_event_t tick = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&tick));
    frame();
}

static void set_survey_two(void)
{
    wifi_survey_t s;
    survey_init(&s);
    s.ap_count = 2u;
    memcpy(s.aps[0].ssid, "AKN-Test", 8u);
    s.aps[0].ssid_len = 8u;
    s.aps[0].channel = 6u;
    s.aps[0].has_aps_fields = true;
    memcpy(s.aps[1].ssid, "CafeNet", 7u);
    s.aps[1].ssid_len = 7u;
    s.aps[1].channel = 11u;
    s.aps[1].has_aps_fields = true;
    ui_port_wifi_set_survey(&s);
}

static void begin(bool with_survey)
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
    ui_port_wifi_ap_reset();
    ui_port_worker_inline(true);
    ui_port_storage_clear_files();
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    ui_port_reset_records();
    if (with_survey) {
        set_survey_two();
    }
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("eviltwin"));
    frame();
}

static void assert_setup_footer(void)
{
    ui_port_narrow_assert_text("footer", &gfx_font_mono10, AKN_THEME_TEXT_X, 216,
                               "single radio: AP only", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("footer", &gfx_font_mono10, AKN_THEME_TEXT_X, 228,
                               "captures saved to storage", AKN_THEME_FG, AKN_THEME_BG);
}

static void assert_no_secrets_in_log(void)
{
    static const char *const bad[] = {"AKN-Test", "CafeNet", "AKN-Setup", "aknportal1",
                                      "alice",    "s@cret",  "bob"};
    for (size_t i = 0u; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        for (size_t k = 0u; k < sizeof bad / sizeof bad[0]; k++) {
            TEST_ASSERT_NULL_MESSAGE(strstr(line, bad[k]), line);
        }
    }
}

static void go_start_row(void)
{
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
}

static void test_setup_options_and_confirmation(void)
{
    begin(true);
    ui_port_narrow_assert_inside("setup", true);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "AKN-Test", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 6", false, false);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Security", "open", false, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Password", "-", false, false);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Template", "Wi-Fi login", false,
                              false);
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start portal", "OK", false, false);
    assert_setup_footer();

    /* SSID cycles survey APs then manual; survey selection adopts the AP channel. */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "CafeNet", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 11", false, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "AKN-Setup", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 11", false, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "CafeNet", true, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "AKN-Test", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 6", false, false);

    /* Channel wraps 1..14. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 5", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 6", true, false);

    /* Security toggles and enables the password row. */
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Security", "open", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Security", "WPA2", true, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Password", "set(10)", false, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Security", "open", true, false);

    /* Password row is inert while open; template cycles two built-ins. */
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Password", "-", true, false);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Password", "-", true, false);
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Template", "Wi-Fi login", true,
                              false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Template", "router update", true,
                              false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Template", "Wi-Fi login", true,
                              false);

    /* Select manual SSID, then confirm: names SSID/channel/template and
     * carries both honest lines. */
    press(AKN_KEY_UP);
    press(AKN_KEY_UP);
    press(AKN_KEY_UP);
    press(AKN_KEY_UP);
    press(AKN_KEY_RIGHT);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "AKN-Setup", true, false);
    go_start_row();
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start portal", "OK", true, false);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start evil twin?",
        "SSID AKN-Setup\nch=11 open Wi-Fi login\ncaptures are saved to storage\n"
        "same radio cannot run evil twin AP and deauth/monitor together",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK); /* cancel */
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_ap_opens());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: start cancelled"));
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start portal", "OK", true, false);

    press(AKN_KEY_BACK); /* leave app */
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: closed"));
    TEST_ASSERT_EQUAL_UINT(1u, (unsigned)ui_port_wifi_stops());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_tick_running());
    assert_no_secrets_in_log();
}

static void test_manual_ssid_and_password_editors(void)
{
    begin(false); /* no survey APs: manual SSID is selected by default */
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "AKN-Setup", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Channel", "ch 6", false, false);

    /* Manual SSID editor: append at the end, move, delete, save with BACK. */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "SSID (1-32)",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 34,
                               "AKN-Setup[_]", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 50, "len 9/32",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 66,
                               "L/R move U/D char", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 78, "OK add/del",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 90, "BACK save",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_UP); /* append 'a' at the end */
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 34, "AKN-Setup[a]",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 34, "AKN-Setu[p]a",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK); /* delete 'p' */
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 34, "AKN-Setu[a]",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* save -> setup */
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "AKN-Setua", true, false);
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: ssid manual len=9"));

    /* Empty SSID cannot be saved: BACK refuses while the editor stays open. */
    press(AKN_KEY_OK);
    for (int i = 0; i < 9; i++) {
        press(AKN_KEY_LEFT); /* from the append slot onto the last character */
        press(AKN_KEY_OK);   /* delete; cursor returns to the append slot */
    }
    press(AKN_KEY_BACK);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "SSID (1-32)",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 34, "[_]",
                               AKN_THEME_FG, AKN_THEME_BG);
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: open aps=0"));
    /* Append one character and save "a". */
    press(AKN_KEY_UP);
    press(AKN_KEY_BACK);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "SSID", "a", true, false);

    /* WPA2 security + password editor: shorten below 8 and the start is refused. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Security", "WPA2", true, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Password", "set(10)", false, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "WPA2 password (8-63)", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 34,
                               "aknportal1[_]", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 50, "len 10/63",
                               AKN_THEME_FG, AKN_THEME_BG);
    for (int i = 0; i < 3; i++) {
        press(AKN_KEY_LEFT);
        press(AKN_KEY_OK);
    }
    press(AKN_KEY_BACK);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Password", "set(7)", true, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* start -> validation rejects before any dialog */
    ui_port_narrow_assert_dialog("alert", "Invalid setup",
                                 "WPA2 needs an 8-63 char password.", "OK: close");
    press(AKN_KEY_OK); /* close alert */
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_ap_opens());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: confirm refused"));
    assert_no_secrets_in_log();
}

static void test_run_captures_storage_errors_and_stop(void)
{
    begin(true);
    go_start_row();
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start evil twin?",
        "SSID AKN-Test\nch=6 open Wi-Fi login\ncaptures are saved to storage\n"
        "same radio cannot run evil twin AP and deauth/monitor together",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_ap_opens());
    TEST_ASSERT_TRUE(ui_port_wifi_ap_is_open());
    TEST_ASSERT_TRUE(ui_port_wifi_ap_tick_running());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops()); /* survey yields to the AP */
    const portal_cfg_t *cfg = ui_port_wifi_ap_last_cfg();
    TEST_ASSERT_EQUAL_UINT8(8u, cfg->ssid_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY("AKN-Test", cfg->ssid, 8u);
    TEST_ASSERT_EQUAL_UINT8(6u, cfg->channel);
    TEST_ASSERT_EQUAL_INT(PORTAL_SEC_OPEN, cfg->security);
    TEST_ASSERT_EQUAL_UINT8(PORTAL_TEMPLATE_WIFI_LOGIN, cfg->template_id);

    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "AP UP ch=6 open", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "SSID AKN-Test", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "portal 192.168.4.1", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "clients 0",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "captures 0 saved 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "BACK stops now", AKN_THEME_FG, AKN_THEME_BG);

    ui_port_wifi_ap_set_clients(2u);
    publish_tick(1000000u);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "clients 2",
                               AKN_THEME_FG, AKN_THEME_BG);

    /* First PATH POST: parsed raw, saved as captures/portal_0001.txt. */
    const char *b1 = "username=ali%63e&password=s%40cret";
    ui_port_wifi_ap_set_timestamp(7000u);
    TEST_ASSERT_EQUAL(AKN_OK, ui_port_wifi_ap_post("192.168.4.2", b1, strlen(b1)));
    publish_tick(1500000u);
    TEST_ASSERT_EQUAL_STRING(
        "timestamp=7000 client=192.168.4.2 fields=2 username=\"alice\" password=\"s@cret\"\n",
        ui_port_storage_file("portal_0001.txt"));
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "captures 1 saved 1", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Existing non-portal and higher-index files are handled: next is 0004. */
    ui_port_storage_add_file("notes.txt", "ignore\n");
    ui_port_storage_add_file("portal_0003.txt", "older\n");
    ui_port_wifi_ap_set_timestamp(8000u);
    TEST_ASSERT_EQUAL(AKN_OK, ui_port_wifi_ap_post("192.168.4.3",
                                                   "username=bob&password=x", 23u));
    publish_tick(2000000u);
    TEST_ASSERT_EQUAL_STRING(
        "timestamp=8000 client=192.168.4.3 fields=2 username=\"bob\" password=\"x\"\n",
        ui_port_storage_file("portal_0004.txt"));
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "captures 2 saved 2", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Malformed form: rejected, no capture, no file. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      ui_port_wifi_ap_post("192.168.4.2", "username=bad%", 13u));
    publish_tick(2500000u);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "captures 2 saved 2", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Exported volume: honest BUSY error shown, no crash, no file. */
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 0u, 0u);
    ui_port_wifi_ap_set_timestamp(9000u);
    TEST_ASSERT_EQUAL(AKN_OK, ui_port_wifi_ap_post("192.168.4.2",
                                                   "username=eve&password=z", 23u));
    publish_tick(3000000u);
    TEST_ASSERT_NULL(ui_port_storage_file("portal_0005.txt"));
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: save failed: Busy"));
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "captures 3 saved 2", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "save err: Busy", AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "BACK stops now", AKN_THEME_FG, AKN_THEME_BG);

    /* BACK stops AP/HTTP/DNS and the tick immediately. */
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_wifi_ap_is_open());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_ap_closes());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: stop reason=user captures=3 saved=2 failed=1"));
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 20, "AP down",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "STOPPED: user", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "SSID AKN-Test ch=6", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "captures 3 saved 2", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "failed 1: Busy", AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "OK/BACK: setup", AKN_THEME_FG, AKN_THEME_BG);
    assert_setup_footer();

    press(AKN_KEY_BACK); /* stopped -> setup */
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start portal", "OK", true, false);
    press(AKN_KEY_BACK); /* setup -> launcher */
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: closed"));
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_ap_closes());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    assert_no_secrets_in_log();
}

static void test_wpa2_router_template_and_exit_while_running(void)
{
    begin(false);
    press(AKN_KEY_DOWN);  // Channel
    press(AKN_KEY_DOWN);  // Security
    press(AKN_KEY_RIGHT); // WPA2
    press(AKN_KEY_DOWN);  // Password
    press(AKN_KEY_DOWN);  // Template
    press(AKN_KEY_RIGHT); // router update
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Template", "router update", true,
                              false);
    press(AKN_KEY_DOWN);  // Start portal
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start evil twin?",
        "SSID AKN-Setup\nch=6 WPA2 router update\ncaptures are saved to storage\n"
        "same radio cannot run evil twin AP and deauth/monitor together",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_ap_opens());
    TEST_ASSERT_TRUE(ui_port_wifi_ap_is_open());
    const portal_cfg_t *cfg = ui_port_wifi_ap_last_cfg();
    TEST_ASSERT_EQUAL_UINT8(9u, cfg->ssid_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY("AKN-Setup", cfg->ssid, 9u);
    TEST_ASSERT_EQUAL_UINT8(6u, cfg->channel);
    TEST_ASSERT_EQUAL_INT(PORTAL_SEC_WPA2_PSK, cfg->security);
    TEST_ASSERT_EQUAL_STRING("aknportal1", cfg->password);
    TEST_ASSERT_EQUAL_UINT8(PORTAL_TEMPLATE_ROUTER_UPDATE, cfg->template_id);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "AP UP ch=6 wpa2", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "SSID AKN-Setup", AKN_THEME_FG, AKN_THEME_BG);

    /* Leaving the app while running closes AP/HTTP/DNS and the tick in on_stop. */
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_pop_to_root());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_is_open());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wifi_ap_closes());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: stop reason=user"));
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: closed"));
    assert_no_secrets_in_log();
}

static void test_ap_open_failure_stays_in_setup(void)
{
    begin(false);
    ui_port_wifi_ap_fail_open(AKN_ERR_IO);
    go_start_row();
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start evil twin?",
        "SSID AKN-Setup\nch=6 open Wi-Fi login\ncaptures are saved to storage\n"
        "same radio cannot run evil twin AP and deauth/monitor together",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    ui_port_narrow_assert_dialog("alert", "AP error", "The access point could not start.",
                                 "OK: close");
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_ap_opens());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_ap_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: ap open failed: I/O error"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops()); /* single radio: survey stopped first */
    press(AKN_KEY_OK); /* close alert */
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start portal", "OK", true, false);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("portal: closed"));
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_ap_closes());
    assert_no_secrets_in_log();
}

static void test_short_password_refused_before_dialog(void)
{
    begin(false);
    press(AKN_KEY_DOWN);  // Channel
    press(AKN_KEY_DOWN);  // Security
    press(AKN_KEY_RIGHT); // WPA2
    press(AKN_KEY_DOWN);  // Password
    press(AKN_KEY_OK);    // open password editor
    ui_port_narrow_assert_text("editor", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "WPA2 password (8-63)", AKN_THEME_ACCENT, AKN_THEME_BG);
    for (int i = 0; i < 3; i++) {
        press(AKN_KEY_LEFT);
        press(AKN_KEY_OK);
    }
    press(AKN_KEY_BACK);   // save 7 chars
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Password", "set(7)", true, false);
    press(AKN_KEY_DOWN);   // Template
    press(AKN_KEY_DOWN);   // Start portal
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("alert", "Invalid setup",
                                 "WPA2 needs an 8-63 char password.", "OK: close");
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wifi_ap_opens());
    assert_no_secrets_in_log();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_setup_options_and_confirmation);
    RUN_TEST(test_manual_ssid_and_password_editors);
    RUN_TEST(test_run_captures_storage_errors_and_stop);
    RUN_TEST(test_wpa2_router_template_and_exit_while_running);
    RUN_TEST(test_ap_open_failure_stays_in_setup);
    RUN_TEST(test_short_password_refused_before_dialog);
    return UNITY_END();
}
