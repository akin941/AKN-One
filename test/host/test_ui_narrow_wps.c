/*
 * test_ui_narrow_wps.c — the WiFi: WPS PIN app on the 240x240 kit panel
 * (TASKS.md AKN-0034, ADR-0082): warning, survey target list, manual target,
 * mode setup, BSSID/PIN editors, confirmation dialog, running split and
 * single screens (stages, progress, masked PIN, first-half-found, backoff
 * countdown), DONE with wrapped secrets, save dialog/saved screen and
 * LOCKED result — every screen drawn whole inside the panel.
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
#include "akn_storage.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "survey.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "ui_port_wifi.h"
#include "ui_port_wps_air.h"
#include "unity.h"

extern const akn_app_t app_wps;
static const akn_app_t *const k_apps[] = {&app_wps};
static bool s_inited;
static const uint8_t k_ap[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};

#define X AKN_THEME_TEXT_X
#define M10 (&gfx_font_mono10)

void setUp(void)
{
}

void tearDown(void)
{
    (void)akn_ui_pop_to_root();
    akn_ui_tick();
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

static void assert_line(const char *screen, int16_t y, const char *text, uint16_t fg)
{
    ui_port_narrow_assert_text(screen, M10, X, y, text, fg, AKN_THEME_BG);
}

static void set_survey(bool with_wps)
{
    wifi_survey_t s;
    survey_init(&s);
    if (with_wps) {
        s.ap_count = 1u;
        memcpy(s.aps[0].bssid, k_ap, 6u);
        memcpy(s.aps[0].ssid, "LabAP", 5u);
        s.aps[0].ssid_len = 5u;
        s.aps[0].channel = 6u;
        s.aps[0].has_aps_fields = true;
        s.aps[0].sec_valid = true;
        s.aps[0].sec.wps_present = true;
    }
    ui_port_wifi_set_survey(&s);
}

static void begin_scene(ui_wps_scene_t scene, bool support_wps)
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
    ui_port_wps_air_reset();
    ui_port_wps_air_set_scene(scene);
    ui_port_worker_inline(true);
    ui_port_storage_clear_files();
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    ui_port_reset_records();
    set_survey(support_wps);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("wps"));
    frame();
}

static void begin(ui_wps_scene_t scene)
{
    begin_scene(scene, true);
}

static void enter_pin_00010009(void)
{
    for (int i = 0; i < 8; i++) {
        press(AKN_KEY_OK);
        if (i < 7) {
            press(AKN_KEY_RIGHT);
        }
    }
    press(AKN_KEY_UP);
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_LEFT);
    }
    press(AKN_KEY_DOWN);
    press(AKN_KEY_BACK);
}

static void open_mode_split(void)
{
    press(AKN_KEY_OK); /* warning -> target */
    press(AKN_KEY_OK); /* AP -> mode */
}

static void start_split(void)
{
    open_mode_split();
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
}

static void assert_footer(const char *screen, const char *l1, const char *l2)
{
    assert_line(screen, 216, l1, AKN_THEME_FG);
    assert_line(screen, 228, l2, AKN_THEME_FG);
}

static void test_narrow_setup_single_success_done_save(void)
{
    begin(UI_WPS_SCENE_SPLIT_SUCCESS);
    ui_port_narrow_assert_inside("warn", true);
    assert_line("warn", 20, "WPS PIN test", AKN_THEME_ACCENT);
    assert_line("warn", 34, "authorised lab only", AKN_THEME_ACTIVE);
    assert_line("warn", 48, "3 wrong PINs can lock WPS", AKN_THEME_ERROR);
    assert_line("warn", 62, "owned AP only; 5 s/attempt", AKN_THEME_FG);
    assert_line("warn", 76, "PIN/PSK are not logged", AKN_THEME_FG);
    assert_line("warn", 90, "split or single PIN mode", AKN_THEME_FG);
    assert_line("warn", 110, "OK: continue  BACK: exit", AKN_THEME_ACCENT);

    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("target", true);
    assert_line("target", 20, "WPS targets 1+manual", AKN_THEME_ACCENT);
    ui_port_narrow_assert_text("target", M10, X, 34, "LabAP  ch6", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("target", M10, X, 48, "Manual BSSID/channel", AKN_THEME_FG,
                               AKN_THEME_BG);
    assert_footer("target", "UP/DOWN select  OK open", "Survey WPS IE or manual");

    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("mode_split", true);
    ui_port_narrow_assert_row("mode_split", 0, X, "Mode", "Split PIN scan", true, false);
    ui_port_narrow_assert_row("mode_split", 1, X, "PIN", "-", false, false);
    ui_port_narrow_assert_row("mode_split", 2, X, "Start", "OK", false, false);
    assert_line("mode_split", 96, "Split: 10000 + 1000 tries", AKN_THEME_FG);
    assert_line("mode_split", 108, "3 fails -> 30 s backoff", AKN_THEME_FG);
    assert_line("mode_split", 120, "max 3 lockouts; AP lock locks", AKN_THEME_FG);
    assert_line("mode_split", 132, "owned AP only; 5 s/attempt", AKN_THEME_FG);
    assert_footer("mode_split", "OK edit/toggle  BACK back", "PIN/PSK not logged");

    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_inside("mode_single", true);
    ui_port_narrow_assert_row("mode_single", 0, X, "Mode", "Single PIN", true, false);
    ui_port_narrow_assert_row("mode_single", 1, X, "PIN", "not set", false, false);
    assert_line("mode_single", 96, "Single: one 8-digit PIN", AKN_THEME_FG);

    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("pin_editor", true);
    assert_line("pin_editor", 20, "WPS PIN (8 digits)", AKN_THEME_ACCENT);
    assert_line("pin_editor", 34, "[_]", AKN_THEME_FG);
    assert_line("pin_editor", 50, "len 0/8", AKN_THEME_FG);
    assert_line("pin_editor", 82, "L/R move U/D char", AKN_THEME_FG);
    assert_line("pin_editor", 94, "OK add/del", AKN_THEME_FG);
    assert_line("pin_editor", 106, "BACK save/check", AKN_THEME_FG);
    assert_line("pin_editor", 118, "8th digit is checksum", AKN_THEME_FG);

    press(AKN_KEY_BACK); /* empty -> checksum error shown, stays */
    ui_port_narrow_assert_inside("pin_editor_err", true);
    assert_line("pin_editor_err", 66, "8 digits + checksum needed", AKN_THEME_ERROR);

    enter_pin_00010009();
    ui_port_narrow_assert_inside("mode_pin_set", true);
    ui_port_narrow_assert_row("mode_pin_set", 1, X, "PIN", "********", true, false);

    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_row("mode_start", 2, X, "Start", "OK", true, false);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm", "Start WPS PIN?",
        "SSID LabAP ch=6\nBSSID 00:11:22:33:44:55\nsingle ******** 3f/30s\n"
        "owned/authorised AP only",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    ui_port_narrow_assert_inside("running", true);
    assert_line("running", 20, "WPS single ch=6", AKN_THEME_ACCENT);
    assert_line("running", 32, "SSID LabAP", AKN_THEME_FG);
    assert_line("running", 44, "BSSID 00:11:22:33:44:55", AKN_THEME_FG);
    assert_line("running", 56, "stage idle", AKN_THEME_ACTIVE);
    assert_line("running", 68, "attempts 0", AKN_THEME_FG);
    assert_line("running", 80, "single PIN ********", AKN_THEME_FG);
    assert_line("running", 92, "PIN ********", AKN_THEME_FG);
    assert_line("running", 104, "3 wrong PINs can lock WPS", AKN_THEME_FG);
    assert_line("running", 128, "BACK stops now", AKN_THEME_FG);
    assert_footer("running", "lab owned AP only", "PIN/PSK not logged");

    publish_tick(100000u);
    ui_port_narrow_assert_inside("running_auth", true);
    assert_line("running_auth", 56, "stage auth", AKN_THEME_ACTIVE);
    for (unsigned i = 1u; i <= 8u; i++) {
        publish_tick(100000u + (uint64_t)i * 50000u);
    }
    ui_port_narrow_assert_inside("running_done_stage", true);
    assert_line("running_done_stage", 56, "stage M8 done", AKN_THEME_ACTIVE);
    publish_tick(700000u);

    ui_port_narrow_assert_inside("result_done", true);
    assert_line("result_done", 20, "DONE: WPS PIN found", AKN_THEME_ACTIVE);
    assert_line("result_done", 32, "PIN 00010009", AKN_THEME_FG);
    assert_line("result_done", 44, "SSID LabAP", AKN_THEME_FG);
    assert_line("result_done", 56, "PSK LabPsk123456", AKN_THEME_FG);
    assert_line("result_done", 68, "auth 0x0020 encr 0x0008", AKN_THEME_FG);
    assert_line("result_done", 80, "attempts 1", AKN_THEME_FG);
    assert_line("result_done", 216, "OK: Save  BACK: target", AKN_THEME_ACCENT);
    assert_line("result_done", 228, "PIN/PSK not logged", AKN_THEME_FG);

    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "save_dialog", "Save WPS result?",
        "captures/wps_result_NNNN.txt\nPIN/SSID/PSK in plain text\nauthorised test only\n"
        "keep this file private",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    ui_port_narrow_assert_inside("saved", true);
    assert_line("saved", 20, "SAVED: WPS result", AKN_THEME_ACTIVE);
    assert_line("saved", 34, "captures/wps_result_0001.txt", AKN_THEME_ACTIVE);
    assert_line("saved", 46, "PIN/SSID/PSK stored", AKN_THEME_FG);
    assert_line("saved", 58, "authorised test record", AKN_THEME_FG);
    assert_line("saved", 70, "keep this file private", AKN_THEME_FG);
    assert_line("saved", 82, "PIN/PSK were not logged", AKN_THEME_FG);
    assert_line("saved", 216, "OK/BACK: target", AKN_THEME_ACCENT);
    assert_line("saved", 228, "authorised lab only", AKN_THEME_FG);
}

static void test_narrow_split_half_progress_and_backoff(void)
{
    begin(UI_WPS_SCENE_SPLIT_SUCCESS);
    start_split();
    ui_port_narrow_assert_inside("split_run", true);
    assert_line("split_run", 20, "WPS split ch=6", AKN_THEME_ACCENT);
    assert_line("split_run", 80, "first 0/10000", AKN_THEME_FG);
    assert_line("split_run", 92, "second 0/1000", AKN_THEME_FG);
    assert_line("split_run", 104, "fails 0/3 lockouts 0/3", AKN_THEME_FG);
    assert_line("split_run", 128, "PIN ********", AKN_THEME_FG);
    assert_line("split_run", 140, "BACK stops now", AKN_THEME_FG);

    uint64_t now = 100000u;
    for (int i = 0; i < 20; i++) {
        publish_tick(now);
        now += 50000u;
    }
    ui_port_narrow_assert_inside("split_half", true);
    assert_line("split_half", 68, "attempts 2", AKN_THEME_FG);
    assert_line("split_half", 80, "first 10000/10000", AKN_THEME_FG);
    assert_line("split_half", 92, "second 0/1000", AKN_THEME_FG);
    assert_line("split_half", 116, "first half found", AKN_THEME_ACTIVE);
    assert_line("split_half", 128, "PIN ********", AKN_THEME_FG);
    assert_line("split_half", 140, "BACK stops now", AKN_THEME_FG);

    /* Backoff screen in a fresh run: 3 failures, 30 s countdown. */
    (void)akn_ui_pop_to_root();
    frame();
    begin(UI_WPS_SCENE_SPLIT_FAIL);
    ui_port_wps_air_set_stages(1u);
    start_split();
    now = 100000u;
    for (int i = 0; i < 6; i++) {
        publish_tick(now);
        now += 1000u;
    }
    ui_port_narrow_assert_inside("split_backoff", true);
    assert_line("split_backoff", 68, "attempts 3", AKN_THEME_FG);
    assert_line("split_backoff", 80, "first 3/10000", AKN_THEME_FG);
    assert_line("split_backoff", 104, "fails 0/3 lockouts 1/3", AKN_THEME_FG);
    assert_line("split_backoff", 140, "retry after 30 s", AKN_THEME_ERROR);
    assert_line("split_backoff", 152, "BACK stops now", AKN_THEME_FG);
    assert_footer("split_backoff", "lab owned AP only", "PIN/PSK not logged");
}

static void test_narrow_manual_editor_and_locked_result(void)
{
    begin_scene(UI_WPS_SCENE_SINGLE_LOCKED, false);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("target_empty", true);
    assert_line("target_empty", 20, "WPS targets 0+manual", AKN_THEME_ACCENT);
    assert_line("target_empty", 34, "No WPS APs - run Survey first", AKN_THEME_ERROR);
    ui_port_narrow_assert_text("target_empty", M10, X, 48, "Manual BSSID/channel",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("manual", true);
    ui_port_narrow_assert_row("manual", 0, X, "BSSID", "00:11:22:33:44:55", true, false);
    ui_port_narrow_assert_row("manual", 1, X, "Channel", "ch 6", false, false);
    ui_port_narrow_assert_row("manual", 2, X, "Continue", "OK", false, false);
    assert_footer("manual", "Manual target: WPS unknown", "OK edit/select  BACK back");
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("bssid_editor", true);
    assert_line("bssid_editor", 20, "BSSID (17 chars)", AKN_THEME_ACCENT);
    assert_line("bssid_editor", 34, "00:11:22:33:44:55[_]", AKN_THEME_FG);
    assert_line("bssid_editor", 50, "len 17/17", AKN_THEME_FG);
    assert_line("bssid_editor", 82, "L/R move U/D char", AKN_THEME_FG);
    assert_line("bssid_editor", 118, "xx:xx:xx:xx:xx:xx", AKN_THEME_FG);
    press(AKN_KEY_BACK);
    /* channel 7, continue */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("manual_mode", true);
    ui_port_narrow_assert_row("manual_mode", 0, X, "Mode", "Split PIN scan", true, false);
    press(AKN_KEY_RIGHT);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    enter_pin_00010009();
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "manual_confirm", "Start WPS PIN?",
        "SSID (manual) ch=7\nBSSID 00:11:22:33:44:55\nsingle ******** 3f/30s\n"
        "owned/authorised AP only",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);
    uint64_t now = 100000u;
    for (int i = 0; i < 10; i++) {
        publish_tick(now);
        now += 50000u;
    }
    ui_port_narrow_assert_inside("result_locked", true);
    assert_line("result_locked", 20, "LOCKED: router WPS locked", AKN_THEME_ERROR);
    assert_line("result_locked", 32, "attempts 1", AKN_THEME_FG);
    assert_line("result_locked", 44, "retry after 30 s", AKN_THEME_FG);
    assert_line("result_locked", 56, "3 wrong PINs can lock WPS", AKN_THEME_FG);
    assert_line("result_locked", 216, "OK/BACK: target", AKN_THEME_ACCENT);
    assert_line("result_locked", 228, "PIN/PSK not logged", AKN_THEME_FG);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_narrow_setup_single_success_done_save);
    RUN_TEST(test_narrow_split_half_progress_and_backoff);
    RUN_TEST(test_narrow_manual_editor_and_locked_result);
    return UNITY_END();
}
