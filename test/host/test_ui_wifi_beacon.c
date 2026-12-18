/*
 * test_ui_wifi_beacon.c — the real Wi-Fi Beacon/Probe app on the host UI test
 * port at the 240x240 panel (TASKS.md AKN-0007, ADR-0058): mode/preset-SSID/
 * channel/rate/duration setup, honest "frame-level spam" label, explicit
 * confirmation naming mode/channel/rate/duration, running counters, channel
 * hops, fixed/list/random/probe frame vectors, BACK stop, duration end,
 * error paths, app exit while running and no preset SSID in the log.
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
#include "akn_wifi_attack.h"
#include "flood_ctrl.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_wifi_attack.h"
#include "unity.h"

extern const akn_app_t app_wifi_beacon;
static const akn_app_t *const k_apps[] = {&app_wifi_beacon};

static bool s_inited;

void setUp(void) {}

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
    ui_port_wifi_attack_reset();
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("beacon"));
    frame();
}

static void assert_footer(void)
{
    ui_port_narrow_assert_text("footer", &gfx_font_mono10, AKN_THEME_TEXT_X, 216,
                               "frame-level spam", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("footer", &gfx_font_mono10, AKN_THEME_TEXT_X, 228,
                               "not continuous RF jamming", AKN_THEME_FG, AKN_THEME_BG);
}

static bool frame_has_ssid(const uint8_t *f, size_t len, const char *text)
{
    size_t p = DOT11_HDR_LEN + (f[DOT11_OFF_FC] == 0x80u ? DOT11_BEACON_FIXED_LEN : 0u);
    size_t n = strlen(text);
    return p + 2u + n <= len && f[p] == DOT11_IE_ID_SSID && f[p + 1u] == n &&
           memcmp(&f[p + 2u], text, n) == 0;
}

static void assert_no_ssid_in_log(void)
{
    static const char *const names[] = {"AKN-Lab", "AKN-Guest", "AKN-Test", "Free-WiFi",
                                        "CoffeeNet", "IoT-Dev"};
    for (size_t i = 0; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        for (size_t k = 0; k < sizeof names / sizeof names[0]; k++) {
            TEST_ASSERT_NULL_MESSAGE(strstr(line, names[k]), line);
        }
    }
}

static void test_setup_rows_options_and_honest_label(void)
{
    begin();
    ui_port_narrow_assert_inside("setup", true);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Beacon fixed", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "4 fixed", false, false);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "ch 6", false, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Rate", "100ms", false, false);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Duration", "10s", false, false);
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start flood", "OK", false, false);
    assert_footer();

    /* Mode cycles through all four and wraps. */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Beacon random", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "-", false, false);
    press(AKN_KEY_DOWN); /* SSIDs: not adjustable for random */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "-", true, false);
    press(AKN_KEY_UP);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Probe wildcard", true, false);
    press(AKN_KEY_LEFT);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Beacon fixed", true, false);

    /* SSID preset count: 4 -> 6 -> 2 -> 4. */
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "4 fixed", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "6 fixed", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "2 fixed", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "4 fixed", true, false);

    /* Channel: single channels and both hop presets wrap in order. */
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "ch 6", true, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "ch 5", true, false);
    press(AKN_KEY_RIGHT);
    for (int i = 0; i < 9; i++) {
        press(AKN_KEY_RIGHT); /* ch7..ch14 -> hop 1,6,11 */
    }
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "hop 1,6,11", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "hop 1-13", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "ch 1", true, false);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_RIGHT);
    }
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "ch 6", true, false);

    /* Rate and duration presets. */
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Rate", "100ms", true, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Rate", "50ms", true, false);
    press(AKN_KEY_RIGHT);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Duration", "30s", true, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Duration", "10s", true, false);
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start flood", "OK", true, false);
    assert_footer();

    /* Cancel from the confirmation dialog leaves everything idle. */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("cancel", "Start beacon?",
                                 "Beacon fixed SSID x4\nch=6\nrate=100ms dur=10s\n"
                                 "frame-level spam\nnot continuous RF jamming",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK);
    TEST_ASSERT_EQUAL_INT(0, ui_port_wifi_attack_opens());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: start cancelled"));
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start flood", "OK", true, false);

    press(AKN_KEY_BACK); /* setup -> launcher */
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: closed"));
    assert_no_ssid_in_log();
}

static void test_fixed_beacon_run_and_user_stop(void)
{
    begin();
    press(AKN_KEY_DOWN); /* SSIDs */
    press(AKN_KEY_DOWN); /* Channel */
    press(AKN_KEY_DOWN); /* Rate */
    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_DOWN); /* Start flood */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("confirm", "Start beacon?",
                                 "Beacon fixed SSID x4\nch=6\nrate=100ms dur=10s\n"
                                 "frame-level spam\nnot continuous RF jamming",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_opens());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_EQUAL_UINT8(6, ui_port_wifi_attack_channel());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(0, ui_port_wifi_attack_tx_count());
    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE BEACON FIXED", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "CH 6 hop=off",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "SSID fixed x4",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "rate=100ms dur=10s", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "sent 0 elapsed=0.0s rem=10.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "TX ok: 0  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92, "BACK stops now",
                               AKN_THEME_FG, AKN_THEME_BG);
    assert_footer();

    /* First frame at +100 ms: fixed BSSID, "AKN-Lab", channel 6. */
    publish_tick(100000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    static const uint8_t want_lab[54] = {
        0x80, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31,
        0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31,
        0x00, 0x00,
        0xA0, 0x86, 0x01, 0x00, 0x00, 0x00, 0x00, 0x00, /* 100000 us LE64 */
        0x64, 0x00, 0x01, 0x00,
        0x00, 0x07, 'A', 'K', 'N', '-', 'L', 'a', 'b',
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96,
        0x03, 0x01, 0x06,
    };
    TEST_ASSERT_EQUAL_size_t(sizeof want_lab, ui_port_wifi_attack_last_len());
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_lab, ui_port_wifi_attack_last_frame(), sizeof want_lab);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "sent 1 elapsed=0.1s rem=9.9s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "TX ok: 1  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    publish_tick(150000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());

    /* Second frame: the next preset SSID, "AKN-Guest". */
    publish_tick(200000u);
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_attack_tx_count());
    TEST_ASSERT_EQUAL_size_t(56u, ui_port_wifi_attack_last_len());
    TEST_ASSERT_TRUE(
        frame_has_ssid(ui_port_wifi_attack_last_frame(), ui_port_wifi_attack_last_len(),
                       "AKN-Guest"));
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "sent 2 elapsed=0.2s rem=9.8s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "TX ok: 2  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* BACK stops immediately and returns the radio to a safe state. */
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_closes());
    ui_port_narrow_assert_inside("stopped", true);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE BEACON FIXED", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "STOPPED: user",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "CH 6 hop=off",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "SSID fixed x4",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "sent 2 elapsed=0.2s rem=9.8s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "TX ok: 2  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "rate=100ms dur=10s", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "OK/BACK: setup", AKN_THEME_FG, AKN_THEME_BG);
    assert_footer();
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: stop reason=user sent=2 elapsed=200 remaining=9800"));

    publish_tick(300000u); /* late tick after stop sends nothing */
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_attack_tx_count());

    press(AKN_KEY_BACK); /* stopped -> setup */
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start flood", "OK", true, false);
    press(AKN_KEY_BACK); /* setup -> launcher */
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: closed"));
    assert_no_ssid_in_log();
}

static void test_probe_wildcard_hop_and_duration_end(void)
{
    begin();
    press(AKN_KEY_RIGHT); /* Beacon random */
    press(AKN_KEY_RIGHT); /* Probe wildcard */
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Probe wildcard", true, false);
    press(AKN_KEY_DOWN); /* SSIDs: "-" for wildcard */
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "-", true, false);
    press(AKN_KEY_DOWN); /* Channel */
    for (int i = 0; i < 9; i++) {
        press(AKN_KEY_RIGHT);
    }
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Channel", "hop 1,6,11", true, false);
    press(AKN_KEY_DOWN); /* Rate */
    press(AKN_KEY_DOWN); /* Duration */
    press(AKN_KEY_LEFT); /* 10s -> 5s */
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Duration", "5s", true, false);
    press(AKN_KEY_DOWN); /* Start flood */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("confirm", "Start probe?",
                                 "Probe wildcard SSID\nch=1,6,11\nrate=100ms dur=5s\n"
                                 "frame-level spam\nnot continuous RF jamming",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_EQUAL_UINT8(1, ui_port_wifi_attack_channel());
    TEST_ASSERT_TRUE(ui_port_wifi_attack_tick_running());
    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE PROBE WILDCARD", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "CH 1 hop=1,6,11", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "SSID wildcard", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "rate=100ms dur=5s", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "sent 0 elapsed=0.0s rem=5.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "TX ok: 0  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 92, "BACK stops now",
                               AKN_THEME_FG, AKN_THEME_BG);
    assert_footer();

    /* +100 ms: wildcard probe request on channel 1. */
    publish_tick(100000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    static const uint8_t want_probe[35] = {
        0x40, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x00,
        0x00, 0x00,
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96,
        0x03, 0x01, 0x01,
    };
    TEST_ASSERT_EQUAL_size_t(sizeof want_probe, ui_port_wifi_attack_last_len());
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_probe, ui_port_wifi_attack_last_frame(), sizeof want_probe);

    /* Dwell 500 ms: channel hops 1 -> 6 -> 11 -> 1 while the rate stays 100 ms. */
    for (uint32_t i = 2u; i <= 49u; i++) {
        uint64_t now = (uint64_t)i * 100000u;
        publish_tick(now);
        if (i == 5u) {
            TEST_ASSERT_EQUAL_UINT8(6, ui_port_wifi_attack_channel());
            TEST_ASSERT_EQUAL_UINT8(6u, ui_port_wifi_attack_last_frame()[34]);
        } else if (i == 10u) {
            TEST_ASSERT_EQUAL_UINT8(11, ui_port_wifi_attack_channel());
            TEST_ASSERT_EQUAL_UINT8(11u, ui_port_wifi_attack_last_frame()[34]);
        } else if (i == 15u) {
            TEST_ASSERT_EQUAL_UINT8(1, ui_port_wifi_attack_channel());
            TEST_ASSERT_EQUAL_UINT8(1u, ui_port_wifi_attack_last_frame()[34]);
        }
    }
    TEST_ASSERT_EQUAL_INT(49, ui_port_wifi_attack_tx_count());
    TEST_ASSERT_EQUAL_UINT8(1, ui_port_wifi_attack_channel());
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "CH 1 hop=1,6,11", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "sent 49 elapsed=4.9s rem=0.1s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "TX ok: 49  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Duration end at 5 s: done, radio closed, tick stopped, no extra send. */
    publish_tick(5000000u);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_closes());
    TEST_ASSERT_EQUAL_INT(49, ui_port_wifi_attack_tx_count());
    ui_port_narrow_assert_inside("stopped", true);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE PROBE WILDCARD", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "STOPPED: done",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "CH 1 hop=1,6,11", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "SSID wildcard", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "sent 49 elapsed=5.0s rem=0.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "TX ok: 49  err: 0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "rate=100ms dur=5s", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "OK/BACK: setup", AKN_THEME_FG, AKN_THEME_BG);
    assert_footer();
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: stop reason=done sent=49 elapsed=5000 remaining=0"));
    publish_tick(5100000u);
    TEST_ASSERT_EQUAL_INT(49, ui_port_wifi_attack_tx_count());

    press(AKN_KEY_BACK); /* stopped -> setup */
    press(AKN_KEY_BACK); /* setup -> launcher */
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: closed"));
    assert_no_ssid_in_log();
}

static void test_probe_list_random_errors_and_exit(void)
{
    begin();
    /* Part A: Probe list, fixed preset SSIDs cycle. */
    press(AKN_KEY_RIGHT); /* random */
    press(AKN_KEY_RIGHT); /* wildcard */
    press(AKN_KEY_RIGHT); /* list */
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Probe list", true, false);
    press(AKN_KEY_DOWN); /* SSIDs */
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "4 fixed", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "6 fixed", true, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "4 fixed", true, false);
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN); /* Channel, Rate, Duration, Start flood */
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("confirm", "Start probe?",
                                 "Probe SSID list x4\nch=6\nrate=100ms dur=10s\n"
                                 "frame-level spam\nnot continuous RF jamming",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE PROBE LIST", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "CH 6 hop=off",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "SSID list x4",
                               AKN_THEME_FG, AKN_THEME_BG);

    publish_tick(100000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    static const uint8_t want_probe_lab[42] = {
        0x40, 0x00, 0x00, 0x00,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31,
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
        0x00, 0x00,
        0x00, 0x07, 'A', 'K', 'N', '-', 'L', 'a', 'b',
        0x01, 0x04, 0x82, 0x84, 0x8B, 0x96,
        0x03, 0x01, 0x06,
    };
    TEST_ASSERT_EQUAL_size_t(sizeof want_probe_lab, ui_port_wifi_attack_last_len());
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_probe_lab, ui_port_wifi_attack_last_frame(),
                                  sizeof want_probe_lab);
    publish_tick(200000u);
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_attack_tx_count());
    TEST_ASSERT_EQUAL_size_t(44u, ui_port_wifi_attack_last_len());
    TEST_ASSERT_TRUE(
        frame_has_ssid(ui_port_wifi_attack_last_frame(), ui_port_wifi_attack_last_len(),
                       "AKN-Guest"));
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: stop reason=user sent=2 elapsed=200 remaining=9800"));

    /* Part B: Beacon random from the stopped screen. */
    press(AKN_KEY_BACK); /* stopped -> setup (Start row selected) */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_UP); /* back to Mode */
    }
    press(AKN_KEY_LEFT); /* probe list -> probe wildcard */
    press(AKN_KEY_LEFT); /* probe wildcard -> beacon random */
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Beacon random", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "-", false, false);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("confirm", "Start beacon?",
                                 "Beacon random SSID\nch=6\nrate=100ms dur=10s\n"
                                 "frame-level spam\nnot continuous RF jamming",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE BEACON RANDOM", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "SSID random",
                               AKN_THEME_FG, AKN_THEME_BG);
    publish_tick(300000u); /* run started at clock 200 ms */
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    uint8_t f1[DOT11_FRAME_MAX];
    size_t f1_len = ui_port_wifi_attack_last_len();
    TEST_ASSERT_TRUE(f1_len >= DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 2u + 4u + 6u + 3u);
    TEST_ASSERT_TRUE(f1_len <= DOT11_BEACON_FRAME_MAX);
    memcpy(f1, ui_port_wifi_attack_last_frame(), f1_len);
    TEST_ASSERT_EQUAL_UINT8(0x80u, f1[DOT11_OFF_FC]);
    TEST_ASSERT_EQUAL_UINT8(0x02u, f1[DOT11_OFF_ADDR2] & 0x03u);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(&f1[DOT11_OFF_ADDR2], &f1[DOT11_OFF_ADDR3], 6u);
    size_t p = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN;
    uint8_t slen = f1[p + 1u];
    TEST_ASSERT_TRUE(slen >= FLOOD_RANDOM_SSID_MIN_LEN && slen <= FLOOD_RANDOM_SSID_MAX_LEN);
    for (uint8_t j = 0u; j < slen; j++) {
        TEST_ASSERT_NOT_NULL(strchr(FLOOD_SSID_ALPHABET, (int)f1[p + 2u + j]));
    }
    publish_tick(400000u);
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_attack_tx_count());
    TEST_ASSERT_NOT_EQUAL(0, memcmp(f1, ui_port_wifi_attack_last_frame(), f1_len));
    TEST_ASSERT_EQUAL_UINT8(0x40u, ui_port_wifi_attack_last_frame()[DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0x0Du, ui_port_wifi_attack_last_frame()[DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_UINT8(0x03u, ui_port_wifi_attack_last_frame()[DOT11_OFF_BODY + 2u]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, ui_port_wifi_attack_last_frame()[DOT11_OFF_BODY + 3u]);
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());

    /* Part C: TX failure -> STOPPED(error); radio open failure -> alert;
     * exit while running -> on_stop stops and closes. */
    press(AKN_KEY_BACK); /* stopped -> setup (Start row selected) */
    ui_port_wifi_attack_fail_tx(AKN_ERR_IO);
    press(AKN_KEY_OK); /* confirm dialog */
    press(AKN_KEY_OK); /* confirm */
    publish_tick(500000u); /* run started at clock 400 ms */
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(3, ui_port_wifi_attack_closes());
    TEST_ASSERT_EQUAL_INT(0, ui_port_wifi_attack_tx_count()); /* failed TX not counted */
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "STOPPED: error",
                               AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "sent 0 elapsed=0.1s rem=9.9s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "TX ok: 0  err: 1", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 116,
                               "TX failing: I/O error", AKN_THEME_ERROR, AKN_THEME_BG);
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 128,
                               "(radio mode/policy)", AKN_THEME_ERROR, AKN_THEME_BG);
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: stop reason=error sent=0 elapsed=100 remaining=9900"));

    press(AKN_KEY_BACK); /* stopped -> setup */
    ui_port_wifi_attack_fail_tx(AKN_OK);
    ui_port_wifi_attack_fail_open(AKN_ERR_IO);
    press(AKN_KEY_OK); /* confirm dialog */
    press(AKN_KEY_OK); /* confirm -> open fails */
    ui_port_narrow_assert_dialog("open_fail", "Radio error",
                                 "radio error: I/O error", "OK: close");
    press(AKN_KEY_OK); /* close alert */
    TEST_ASSERT_EQUAL_INT(3, ui_port_wifi_attack_opens()); /* the earlier successful runs */
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start flood", "OK", true, false);

    ui_port_wifi_attack_fail_open(AKN_OK);
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    publish_tick(600000u); /* run started at clock 500 ms */
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    ui_port_key(AKN_KEY_BACK, AKN_KEY_LONG); /* long-BACK unwinds to the launcher */
    frame();
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_FALSE(ui_port_wifi_attack_tick_running());
    TEST_ASSERT_EQUAL_INT(4, ui_port_wifi_attack_closes());
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: closed"));
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: stop reason=user sent=1"));
    assert_no_ssid_in_log();
}

static void test_variant_modes_labels_and_confirm(void)
{
    begin();
    /* Left from Beacon fixed wraps to Probe mix (last mode). */
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Probe mix", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "4 fixed", false, false);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("mix", "Start probe?",
                                 "Probe mix x4\nch=6\nrate=100ms dur=10s\n"
                                 "frame-level spam\nnot continuous RF jamming",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: start cancelled"));
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_UP);
    }

    /* Beacon UTF8: built-in multi-byte SSIDs, no SSID list row. */
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Beacon UTF8", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "SSIDs", "-", false, false);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("utf8", "Start beacon?",
                                 "Beacon UTF8 SSID x2\nch=6\nrate=100ms dur=10s\n"
                                 "frame-level spam\nnot continuous RF jamming",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_UP);
    }

    /* Beacon hidden: zero-length SSID. */
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Beacon hidden", true, false);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("hidden", "Start beacon?",
                                 "Beacon hidden SSID\nch=6\nrate=100ms dur=10s\n"
                                 "frame-level spam\nnot continuous RF jamming",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_UP);
    }

    /* RSN look: the confirmation carries the honest look-only label. */
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Beacon RSN look", true,
                              false);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("rsn", "Start beacon?",
                                 "Beacon RSN look\nch=6\nrate=100ms dur=10s\n"
                                 "RSN IE look only\nopen/no encryption",
                                 "OK: confirm  BACK: cancel");
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK); /* setup -> launcher */
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: closed"));
    assert_no_ssid_in_log();
}

static void test_variant_rsn_look_run(void)
{
    begin();
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_LEFT); /* -> Beacon RSN look */
    }
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "Beacon RSN look", true,
                              false);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    ui_port_narrow_assert_text("rsn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE BEACON RSN LOOK", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("rsn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "SSID RSN look", AKN_THEME_FG, AKN_THEME_BG);

    publish_tick(100000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    const uint8_t *f1 = ui_port_wifi_attack_last_frame();
    size_t len1 = ui_port_wifi_attack_last_len();
    TEST_ASSERT_EQUAL_size_t(76u, len1);
    TEST_ASSERT_EQUAL_UINT8(0x80u, f1[DOT11_OFF_FC]);
    TEST_ASSERT_EQUAL_UINT8(0x11u, f1[34]); /* ESS|privacy capability */
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_RSN, f1[54]);
    TEST_ASSERT_EQUAL_UINT8(DOT11_RSN_IE_LEN, f1[55]);
    TEST_ASSERT_EQUAL_UINT8(0x02u, f1[54 + 2 + 17]); /* WPA2-PSK AKM look */

    publish_tick(200000u);
    TEST_ASSERT_EQUAL_INT(2, ui_port_wifi_attack_tx_count());
    TEST_ASSERT_EQUAL_UINT8(0x08u, ui_port_wifi_attack_last_frame()[54 + 2 + 17]); /* SAE */
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon: stop reason=user sent=2 elapsed=200 remaining=9800"));
    assert_no_ssid_in_log();
}

static void test_variant_probe_mix_run(void)
{
    begin();
    press(AKN_KEY_LEFT); /* -> Probe mix */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_wifi_attack_is_open());
    ui_port_narrow_assert_text("mix_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "MODE PROBE MIX", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("mix_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "SSID mix x4", AKN_THEME_FG, AKN_THEME_BG);

    /* Preset SSIDs cycle with a wildcard every fifth frame; IE set has ext rates. */
    publish_tick(100000u);
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_attack_tx_count());
    const uint8_t *f1 = ui_port_wifi_attack_last_frame();
    TEST_ASSERT_EQUAL_size_t(48u, ui_port_wifi_attack_last_len());
    TEST_ASSERT_EQUAL_UINT8(0x40u, f1[DOT11_OFF_FC]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, f1[DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0x07u, f1[DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY("AKN-Lab", &f1[DOT11_OFF_BODY + 2u], 7u);
    TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_EXT_RATES, f1[DOT11_OFF_BODY + 15u]);
    TEST_ASSERT_EQUAL_UINT8(0x04u, f1[DOT11_OFF_BODY + 16u]);

    publish_tick(200000u);
    TEST_ASSERT_TRUE(frame_has_ssid(ui_port_wifi_attack_last_frame(),
                                    ui_port_wifi_attack_last_len(), "AKN-Guest"));
    publish_tick(300000u);
    TEST_ASSERT_TRUE(frame_has_ssid(ui_port_wifi_attack_last_frame(),
                                    ui_port_wifi_attack_last_len(), "AKN-Test"));
    publish_tick(400000u);
    TEST_ASSERT_TRUE(frame_has_ssid(ui_port_wifi_attack_last_frame(),
                                    ui_port_wifi_attack_last_len(), "Free-WiFi"));
    publish_tick(500000u);
    TEST_ASSERT_EQUAL_size_t(41u, ui_port_wifi_attack_last_len());
    TEST_ASSERT_EQUAL_UINT8(0x00u, ui_port_wifi_attack_last_frame()[DOT11_OFF_BODY + 1u]);
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_wifi_attack_is_open());
    assert_no_ssid_in_log();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_setup_rows_options_and_honest_label);
    RUN_TEST(test_fixed_beacon_run_and_user_stop);
    RUN_TEST(test_probe_wildcard_hop_and_duration_end);
    RUN_TEST(test_probe_list_random_errors_and_exit);
    RUN_TEST(test_variant_modes_labels_and_confirm);
    RUN_TEST(test_variant_rsn_look_run);
    RUN_TEST(test_variant_probe_mix_run);
    return UNITY_END();
}
