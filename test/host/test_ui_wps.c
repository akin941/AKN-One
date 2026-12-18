/*
 * test_ui_wps.c — the real WiFi: WPS PIN app on the host UI test port
 * (TASKS.md AKN-0034, ADR-0082): warning, survey WPS-vendor-IE target list
 * and manual BSSID/channel entry, split (10000 + 1000) and single (checksum)
 * modes, explicit confirmation, running stages/progress/backoff, BACK stop,
 * DONE/LOCKED/NACK/TIMEOUT/ERROR/STOPPED results, Save to
 * captures/wps_result_NNNN.txt with read-back, port-unavailable handling,
 * exit cleanup and a no-PIN/PSK/SSID/BSSID log scan.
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
#include "akn_wps_air_port.h"
#include "survey.h"
#include "ui_port.h"
#include "ui_port_storage.h"
#include "ui_port_wifi.h"
#include "ui_port_wps_air.h"
#include "unity.h"
#include "wps_pin.h"
#include "wps_store.h"

extern const akn_app_t app_wps;
static const akn_app_t *const k_apps[] = {&app_wps};
static bool s_inited;

static const uint8_t k_ap[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
static const uint8_t k_ap2[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x66};

void setUp(void)
{
}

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

static void ticks(uint64_t *now, unsigned n, uint64_t step_us)
{
    for (unsigned i = 0; i < n; i++) {
        publish_tick(*now);
        *now += step_us;
    }
}

static void set_survey(bool with_wps)
{
    wifi_survey_t s;
    survey_init(&s);
    s.ap_count = 2u;
    memcpy(s.aps[0].bssid, k_ap, 6u);
    memcpy(s.aps[0].ssid, "LabAP", 5u);
    s.aps[0].ssid_len = 5u;
    s.aps[0].channel = 6u;
    s.aps[0].has_aps_fields = true;
    s.aps[0].sec_valid = true;
    s.aps[0].sec.wps_present = with_wps;
    s.aps[0].sec.wps_enabled = with_wps;
    memcpy(s.aps[1].bssid, k_ap2, 6u);
    memcpy(s.aps[1].ssid, "Other", 5u);
    s.aps[1].ssid_len = 5u;
    s.aps[1].channel = 11u;
    s.aps[1].has_aps_fields = true;
    s.aps[1].sec_valid = true;
    s.aps[1].sec.wps_present = false;
    ui_port_wifi_set_survey(&s);
}

static void begin_scene(ui_wps_scene_t scene, bool survey_wps)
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
    ui_port_wps_air_reset();
    ui_port_wps_air_set_scene(scene);
    ui_port_worker_inline(true);
    ui_port_storage_clear_files();
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    ui_port_reset_records();
    set_survey(survey_wps);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("wps"));
    frame();
}

static void begin(ui_wps_scene_t scene)
{
    begin_scene(scene, true);
}

static void open_target_mode(void)
{
    press(AKN_KEY_OK); /* warning -> target */
    press(AKN_KEY_OK); /* first WPS AP -> mode */
}

static void start_split(void)
{
    open_target_mode();
    press(AKN_KEY_DOWN); /* Mode -> PIN */
    press(AKN_KEY_DOWN); /* PIN -> Start */
    press(AKN_KEY_OK);   /* confirm dialog */
    press(AKN_KEY_OK);   /* explicit confirm */
}

/* Enter "00010009" into the single-PIN editor opened at its start. */
static void enter_pin_00010009(void)
{
    for (int i = 0; i < 8; i++) {
        press(AKN_KEY_OK); /* append '0' at the end */
        if (i < 7) {
            press(AKN_KEY_RIGHT); /* move past the digit to append next */
        }
    }
    press(AKN_KEY_UP); /* cursor 7: '0' -> '9' */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_LEFT); /* cursor 7 -> 3 */
    }
    press(AKN_KEY_DOWN);  /* cursor 3: '0' -> '1' */
    press(AKN_KEY_BACK);  /* validate checksum and save */
}

static void start_single(void)
{
    open_target_mode();       /* MODE row 0 */
    press(AKN_KEY_RIGHT);     /* Split -> Single */
    press(AKN_KEY_DOWN);      /* PIN row */
    press(AKN_KEY_OK);        /* open PIN editor */
    enter_pin_00010009();
    press(AKN_KEY_DOWN);      /* PIN -> Start */
    press(AKN_KEY_OK);        /* confirm dialog */
    press(AKN_KEY_OK);        /* explicit confirm */
}

static void read_file(const char *name, char *buf, size_t cap)
{
    const char *text = ui_port_storage_file(name);
    TEST_ASSERT_NOT_NULL_MESSAGE(text, name);
    (void)snprintf(buf, cap, "%s", text);
}

static void assert_no_secrets_in_log(void)
{
    static const char *const bad[] = {
        "00010009", "12345670", "LabPsk123456", "LabAP", "00:11:22:33:44:55", "001122334455",
        "444455", "444466",
    };
    for (size_t i = 0u; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        for (size_t k = 0u; k < sizeof bad / sizeof bad[0]; k++) {
            TEST_ASSERT_NULL_MESSAGE(strstr(line, bad[k]), line);
        }
    }
}

static void test_warning_target_filter_and_exit(void)
{
    begin(UI_WPS_SCENE_SPLIT_SUCCESS);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: start"));
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: open aps=1 wifi=scan"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_starts());
    TEST_ASSERT_FALSE(ui_port_wps_air_is_open());
    TEST_ASSERT_FALSE(ui_port_wps_air_tick_running());

    press(AKN_KEY_OK); /* warning -> target */
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: target open aps=1"));
    /* Only the WPS-vendor-IE AP is listed; DOWN reaches manual, UP returns. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_UP);
    press(AKN_KEY_BACK); /* target -> exits app */
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: closed"));
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());
    assert_no_secrets_in_log();
}

static void test_split_success_result_save_and_log_hygiene(void)
{
    begin(UI_WPS_SCENE_SPLIT_SUCCESS);
    start_split();
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: confirm mode=split ch=6"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start WPS PIN?\""));
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: start mode=split ch=6"));
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wps_air_opens());
    TEST_ASSERT_EQUAL_UINT8(6u, ui_port_wps_air_last_channel());
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap, ui_port_wps_air_last_bssid(), 6u);
    TEST_ASSERT_TRUE(ui_port_wps_air_tick_running());
    TEST_ASSERT_EQUAL_INT(1, ui_port_wifi_stops());

    uint64_t now = 100000u;
    ticks(&now, 9u, 50000u);
    /* Nine stage ticks: attempt 1 not completed yet. */
    akn_wps_air_port_status_t st;
    akn_wps_air_port_status(&st);
    TEST_ASSERT_EQUAL(AKN_WPS_AIR_PORT_RUNNING, st.state);
    TEST_ASSERT_EQUAL_UINT32(0u, st.attempted);
    publish_tick(now);
    now += 50000u;
    akn_wps_air_port_status(&st);
    TEST_ASSERT_EQUAL_UINT32(1u, st.attempted);
    TEST_ASSERT_EQUAL(WPS_SCAN_PHASE_FIRST, st.phase);

    /* Attempt 2: first half found (index 1 -> first half 0001). */
    ticks(&now, 10u, 50000u);
    akn_wps_air_port_status(&st);
    TEST_ASSERT_EQUAL(WPS_SCAN_PHASE_SECOND, st.phase);
    TEST_ASSERT_EQUAL_UINT32(1u, st.first_half);
    TEST_ASSERT_EQUAL_UINT32(2u, st.attempted);
    TEST_ASSERT_FALSE(ui_port_log_contains("first half found")); /* UI text, not log */
    assert_no_secrets_in_log();

    /* Attempt 3: full PIN found, fake credential returned. */
    ticks(&now, 10u, 50000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=done attempts=3 retry=0"));
    TEST_ASSERT_FALSE(ui_port_wps_air_is_open());
    TEST_ASSERT_FALSE(ui_port_wps_air_tick_running());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wps_air_closes());
    assert_no_secrets_in_log();

    /* Save asks for explicit confirmation, then writes + reads back. */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: save confirm"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Save WPS result?\""));
    press(AKN_KEY_BACK); /* cancel */
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: save cancelled"));
    TEST_ASSERT_NULL(ui_port_storage_file("wps_result_0001.txt"));

    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: saved index=1"));
    char record[512];
    read_file("wps_result_0001.txt", record, sizeof record);
    TEST_ASSERT_EQUAL_STRING("akn-wps-result 1\n"
                             "pin=00010009\n"
                             "ssid=LabAP\n"
                             "psk=LabPsk123456\n"
                             "bssid=00:11:22:33:44:55\n"
                             "channel=6\n"
                             "mode=split\n"
                             "auth=0x0020\n"
                             "encr=0x0008\n"
                             "attempts=3\n"
                             "note=authorised-test-record\n",
                             record);
    assert_no_secrets_in_log();

    /* Saved -> target; target BACK exits cleanly. */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: back to target"));
    press(AKN_KEY_BACK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: closed"));
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: saved index=1"));
    assert_no_secrets_in_log();
}

static void test_single_pin_checksum_success_and_save(void)
{
    begin(UI_WPS_SCENE_SINGLE_SUCCESS);
    open_target_mode();
    press(AKN_KEY_RIGHT);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: mode single"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* empty PIN: save fails checksum and stays in editor */
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: pin checksum rejected"));
    enter_pin_00010009();
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: single pin valid"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: confirm mode=single ch=6"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Start WPS PIN?\""));
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: start mode=single ch=6"));
    TEST_ASSERT_TRUE(ui_port_wps_air_single_started());
    uint64_t now = 100000u;
    ticks(&now, 10u, 50000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=done attempts=1 retry=0"));
    assert_no_secrets_in_log();

    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: saved index=1"));
    char record[512];
    read_file("wps_result_0001.txt", record, sizeof record);
    TEST_ASSERT_NOT_NULL(strstr(record, "pin=00010009\n"));
    TEST_ASSERT_NOT_NULL(strstr(record, "ssid=LabAP\n"));
    TEST_ASSERT_NOT_NULL(strstr(record, "psk=LabPsk123456\n"));
    TEST_ASSERT_NOT_NULL(strstr(record, "mode=single\n"));
    TEST_ASSERT_NOT_NULL(strstr(record, "attempts=1\n"));
    assert_no_secrets_in_log();
}

static void test_single_nack_locked_timeout_error(void)
{
    /* NACK. */
    begin(UI_WPS_SCENE_SINGLE_NACK);
    start_single();
    uint64_t now = 100000u;
    ticks(&now, 10u, 50000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=nack attempts=1 retry=0"));
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wps_air_closes());
    assert_no_secrets_in_log();
    /* Result OK (not DONE) returns to target; BACK exits. */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: back to target"));
    press(AKN_KEY_BACK);
    frame();

    /* AP lockout with retry-after. */
    begin(UI_WPS_SCENE_SINGLE_LOCKED);
    ui_port_wps_air_set_retry_ms(30000u);
    start_single();
    now = 100000u;
    ticks(&now, 10u, 50000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=locked attempts=1 retry=30000"));
    assert_no_secrets_in_log();
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    frame();

    /* Timeout. */
    begin(UI_WPS_SCENE_SINGLE_TIMEOUT);
    start_single();
    now = 100000u;
    ticks(&now, 10u, 50000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=timeout attempts=1 retry=0"));
    assert_no_secrets_in_log();
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    frame();

    /* Engine/error. */
    begin(UI_WPS_SCENE_ERROR);
    start_single();
    now = 100000u;
    ticks(&now, 10u, 50000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=error attempts=1 retry=0"));
    assert_no_secrets_in_log();
}

static void test_split_backoff_countdown_and_stop(void)
{
    begin(UI_WPS_SCENE_SPLIT_FAIL);
    ui_port_wps_air_set_stages(1u);
    start_split();
    uint64_t now = 100000u;
    /* 1-tick stage walk -> 2 ticks per failed attempt; 3 failures -> backoff. */
    for (int i = 0; i < 6; i++) {
        publish_tick(now);
        now += 30000u;
    }
    akn_wps_air_port_status_t st;
    akn_wps_air_port_status(&st);
    TEST_ASSERT_EQUAL(AKN_WPS_AIR_PORT_RUNNING, st.state);
    TEST_ASSERT_EQUAL(WPS_SCAN_BACKOFF, st.scan_state);
    TEST_ASSERT_EQUAL_UINT32(3u, st.attempted);
    TEST_ASSERT_EQUAL_UINT8(1u, st.lockout_count);
    TEST_ASSERT_TRUE(st.retry_after_ms > 0u);
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wps_air_opens());

    /* Countdown ticks keep the scanner in backoff until 30 s pass. */
    publish_tick(now);
    now += 1000u;
    akn_wps_air_port_status(&st);
    TEST_ASSERT_EQUAL(WPS_SCAN_BACKOFF, st.scan_state);

    /* BACK stops immediately from the running/backoff state, closes the radio. */
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: stop requested"));
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=stopped attempts=3"));
    TEST_ASSERT_FALSE(ui_port_wps_air_is_open());
    TEST_ASSERT_FALSE(ui_port_wps_air_tick_running());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wps_air_closes());
    assert_no_secrets_in_log();
}

static void test_manual_target_entry(void)
{
    begin_scene(UI_WPS_SCENE_SPLIT_SUCCESS, false);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: open aps=0 wifi=scan"));
    press(AKN_KEY_OK); /* warning -> target (no WPS APs, manual row) */
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: target open aps=0"));
    press(AKN_KEY_OK); /* manual target */
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: manual target open ch=6"));
    press(AKN_KEY_OK); /* BSSID editor */
    press(AKN_KEY_BACK); /* unchanged valid MAC */
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: manual bssid set"));
    press(AKN_KEY_DOWN);  /* Channel row */
    press(AKN_KEY_RIGHT); /* 6 -> 7 */
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: manual channel 7"));
    press(AKN_KEY_DOWN); /* Continue */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: manual target ch=7"));
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: start mode=split ch=7"));
    TEST_ASSERT_EQUAL_UINT8(7u, ui_port_wps_air_last_channel());
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_ap, ui_port_wps_air_last_bssid(), 6u);
    assert_no_secrets_in_log();
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=stopped"));
}

static void test_invalid_manual_bssid_rejected(void)
{
    begin_scene(UI_WPS_SCENE_SPLIT_SUCCESS, false);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* BSSID editor, cursor at end */
    press(AKN_KEY_LEFT);
    press(AKN_KEY_OK); /* delete final hex digit: 16 chars */
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: manual bssid rejected"));
    press(AKN_KEY_BACK); /* still in editor? no: stay; force exit with root */
    (void)akn_ui_pop_to_root();
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: closed"));
}

static void test_port_unavailable(void)
{
    begin(UI_WPS_SCENE_UNAVAILABLE);
    start_split();
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: port unavailable"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"WPS port unavailable\""));
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_wps_air_opens());
    TEST_ASSERT_FALSE(ui_port_wps_air_tick_running());
    press(AKN_KEY_OK); /* close alert */
    /* The app remains usable: exit from mode via BACK twice. */
    press(AKN_KEY_BACK);
    press(AKN_KEY_BACK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: closed"));
}

static void test_save_error_when_storage_exported(void)
{
    begin(UI_WPS_SCENE_SINGLE_SUCCESS);
    start_single();
    uint64_t now = 100000u;
    ticks(&now, 10u, 50000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: done result=done"));
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 1u << 20, 1u << 20);
    press(AKN_KEY_OK); /* save confirm */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: save failed"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Save error\""));
    TEST_ASSERT_NULL(ui_port_storage_file("wps_result_0001.txt"));
    assert_no_secrets_in_log();
}

static void test_exit_while_running_closes_radio(void)
{
    begin(UI_WPS_SCENE_SPLIT_SUCCESS);
    start_split();
    uint64_t now = 100000u;
    ticks(&now, 3u, 50000u);
    TEST_ASSERT_TRUE(ui_port_wps_air_tick_running());
    TEST_ASSERT_TRUE(ui_port_wps_air_is_open());
    (void)akn_ui_pop_to_root();
    frame();
    TEST_ASSERT_FALSE(ui_port_wps_air_is_open());
    TEST_ASSERT_FALSE(ui_port_wps_air_tick_running());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_wps_air_closes());
    TEST_ASSERT_TRUE(ui_port_log_contains("wps: closed"));
    assert_no_secrets_in_log();
}

static void test_store_name_parser(void)
{
    uint32_t idx = 0u;
    TEST_ASSERT_TRUE(wps_store_parse_name("wps_result_0001.txt", &idx));
    TEST_ASSERT_EQUAL_UINT32(1u, idx);
    TEST_ASSERT_TRUE(wps_store_parse_name("wps_result_9999.txt", &idx));
    TEST_ASSERT_EQUAL_UINT32(9999u, idx);
    TEST_ASSERT_FALSE(wps_store_parse_name("wps_result_0000.txt", &idx));
    TEST_ASSERT_FALSE(wps_store_parse_name("wps_result_10000.txt", &idx));
    TEST_ASSERT_FALSE(wps_store_parse_name("node_pmkid_0001.22000", &idx));
    TEST_ASSERT_FALSE(wps_store_parse_name("wps_result_12a4.txt", &idx));
    TEST_ASSERT_FALSE(wps_store_parse_name(NULL, &idx));
    TEST_ASSERT_FALSE(wps_store_parse_name("wps_result_0001.txt", NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_warning_target_filter_and_exit);
    RUN_TEST(test_split_success_result_save_and_log_hygiene);
    RUN_TEST(test_single_pin_checksum_success_and_save);
    RUN_TEST(test_single_nack_locked_timeout_error);
    RUN_TEST(test_split_backoff_countdown_and_stop);
    RUN_TEST(test_manual_target_entry);
    RUN_TEST(test_invalid_manual_bssid_rejected);
    RUN_TEST(test_port_unavailable);
    RUN_TEST(test_save_error_when_storage_exported);
    RUN_TEST(test_exit_while_running_closes_radio);
    RUN_TEST(test_store_name_parser);
    return UNITY_END();
}
