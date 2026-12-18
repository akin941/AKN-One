/*
 * test_ui_ble.c — the real BLE Scanner/Spam app on the host UI test port at
 * the 240x240 panel (TASKS.md AKN-0011, ADR-0061): passive scanner list
 * (name/address/type/RSSI/last seen), detail with parsed Flags/UUID16/
 * UUID128/manufacturer/service data and iBeacon/Eddystone detection, spam
 * setup (mode/preset/interval/duration/burst), explicit confirmation with the
 * "TX while scanning is not possible" note, running counters, BACK stop with
 * immediate TX teardown and passive scan resume, duration end, TX error,
 * exit while running, and a no-identifier log scan.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "akn_app.h"
#include "akn_ble_attack.h"
#include "akn_ble_gatt.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_input.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ble_svc.h"
#include "ui_port.h"
#include "ui_port_ble.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const akn_app_t app_ble;
static const akn_app_t *const k_apps[] = {&app_ble};
static bool s_inited;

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
}

static void publish_tick(uint64_t now_us)
{
    hal_host_set_now_us(now_us);
    const akn_event_t tick = {.type = AKN_EVT_TICK};
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&tick));
    frame();
}

static void add_device(ble_svc_t *s, const uint8_t addr[6], uint8_t type, int8_t rssi,
                       const char *name, const uint8_t *ad, size_t ad_len, uint32_t seen_ms,
                       uint32_t seen_count)
{
    TEST_ASSERT_TRUE(s->count < BLE_SVC_MAX_DEVICES);
    ble_device_t *d = &s->dev[s->count];
    memset(d, 0, sizeof(*d));
    memcpy(d->addr, addr, 6);
    d->addr_type = type;
    d->rssi_last = rssi;
    if (name != NULL) {
        d->name_len = (uint8_t)strlen(name);
        memcpy(d->name, name, d->name_len);
    }
    d->last_seen_ms = seen_ms;
    d->seen_count = seen_count;
    d->ad_len = (uint8_t)ad_len;
    memcpy(d->ad, ad, ad_len);
    s->count++;
    s->reports += seen_count;
}

static void make_devices(ble_svc_t *s)
{
    memset(s, 0, sizeof(*s));
    uint8_t ad[AKN_BLE_ADV_MAX];

    /* Device 1: Flags + name "Akn" + two 16-bit UUIDs + manufacturer data. */
    static const uint8_t addr0[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    size_t n = ble_adv_ad_flags(ad, 0, sizeof ad, BLE_AD_FLAG_DEFAULT);
    n = ble_adv_ad_name(ad, n, sizeof ad, "Akn", 3, true);
    static const uint16_t uuids[] = {0x180Fu, 0x180Au};
    n = ble_adv_ad_uuid16(ad, n, sizeof ad, uuids, 2, true);
    static const uint8_t mfg[] = {0x01, 0x02};
    n = ble_adv_ad_mfg(ad, n, sizeof ad, 0x004Cu, mfg, sizeof mfg);
    add_device(s, addr0, 1, -55, "Akn", ad, n, 1000u, 3u);

    /* Device 2: iBeacon preset (Flags + 27-octet iBeacon structure). */
    static const uint8_t addr1[6] = {0x10, 0x11, 0x12, 0x13, 0x14, 0x15};
    static const uint8_t ib_uuid[16] = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
    };
    n = ble_adv_build_ibeacon(ad, sizeof ad, ib_uuid, 0x1234u, 0x5678u, -59);
    add_device(s, addr1, 0, -72, "Beacon", ad, n, 1000u, 1u);

    /* Device 3: Eddystone-URL. */
    static const uint8_t addr2[6] = {0x20, 0x21, 0x22, 0x23, 0x24, 0x25};
    n = ble_adv_build_eddystone_url(ad, sizeof ad, -20, "https://example.com/");
    add_device(s, addr2, 1, -60, "Shop", ad, n, 1000u, 1u);

    /* Device 4: Flags + one complete 128-bit UUID, no name. */
    static const uint8_t addr3[6] = {0x30, 0x31, 0x32, 0x33, 0x34, 0x35};
    static const uint8_t u128[16] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07,
                                     0x08, 0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F};
    n = ble_adv_ad_flags(ad, 0, sizeof ad, BLE_AD_FLAG_DEFAULT);
    n = ble_adv_ad_uuid128(ad, n, sizeof ad, u128, 1, true);
    add_device(s, addr3, 1, -65, NULL, ad, n, 2000u, 2u);

    /* Device 5: Eddystone-UID. */
    static const uint8_t addr4[6] = {0x40, 0x41, 0x42, 0x43, 0x44, 0x45};
    static const uint8_t ns[10] = {0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09};
    static const uint8_t inst[6] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5};
    n = ble_adv_build_eddystone_uid(ad, sizeof ad, -16, ns, inst);
    add_device(s, addr4, 1, -68, "UidTag", ad, n, 2500u, 1u);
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
    hal_host_set_now_us(3000000u);
    ui_port_ble_reset();
    ble_svc_t devices;
    make_devices(&devices);
    ui_port_ble_set_devices(&devices);
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("ble"));
    frame();
}

static void go_spam_row(void)
{
    /* Five devices then the spam row (index 5). */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
}

static void assert_no_identifiers(void)
{
    static const char *const bad[] = {"Akn", "Beacon ", "name=Beacon", "Shop", "UidTag",
                                      "55:44:33", "151413", "252423", "454443"};
    for (size_t i = 0; i < ui_port_log_count(); i++) {
        const char *line = ui_port_log_line(i);
        for (size_t k = 0; k < sizeof bad / sizeof bad[0]; k++) {
            TEST_ASSERT_NULL_MESSAGE(strstr(line, bad[k]), line);
        }
    }
}

static void test_scanner_detail_and_spam_run(void)
{
    begin();

    TEST_ASSERT_EQUAL_INT(1, ui_port_ble_starts());
    TEST_ASSERT_TRUE(ui_port_ble_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: open devices=5 scan=on"));
    TEST_ASSERT_FALSE(ui_port_ble_attack_active());
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_ble_attack_starts());

    ui_port_narrow_assert_inside("scan", true);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 16, "Akn rssi=-55",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 26,
                               "55:44:33:22:11:00 type=random", AKN_THEME_SEL_FG,
                               AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 36, "last=2s seen=3",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 46, "Beacon rssi=-72",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "15:14:13:12:11:10 type=public", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 76, "Shop rssi=-60",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 166, "Advertising spam",
                               AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 176,
                               "Open mode/rate setup", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("scan", &gfx_font_mono10, AKN_THEME_TEXT_X, 228, "scan: passive",
                               AKN_THEME_FG, AKN_THEME_BG);

    /* Device 1 detail: Flags, UUID16, manufacturer data, no beacon. */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "ble: detail dev 1 type=1 rssi=-55 name_len=3 flags=6 uuid16=4 uuid128=0 mfg=4 svc=0 "
        "beacon=none"));
    ui_port_narrow_assert_inside("detail1", true);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "ADDR 55:44:33:22:11:00", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "TYPE random  RSSI -55", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "NAME Akn",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "LAST 2s ago seen=3", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 68, "FLAGS 0x06",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "UUID16 180f 180a", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 92, "UUID128 -",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "MFG 004c len=4 0102", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 116, "SVC -",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 128, "BEACON -",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 144,
                               "OK: GATT explore", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 156,
                               "RIGHT: conn flood", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail1", &gfx_font_mono10, AKN_THEME_TEXT_X, 168,
                               "BACK: scanner", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK); /* detail -> scanner */

    /* Device 2: iBeacon detection from manufacturer data 0x004C/0x0215. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "ble: detail dev 2 type=0 rssi=-72 name_len=6 flags=6 uuid16=0 uuid128=0 mfg=25 svc=0 "
        "beacon=iBeacon"));
    ui_port_narrow_assert_text("detail2", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "MFG 004c len=25 0215010203040506..", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail2", &gfx_font_mono10, AKN_THEME_TEXT_X, 128,
                               "BEACON iBeacon", AKN_THEME_ACTIVE, AKN_THEME_BG);
    press(AKN_KEY_BACK);

    /* Device 3: Eddystone-URL from 0xFEAA service data. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon=eddystone-url"));
    ui_port_narrow_assert_text("detail3", &gfx_font_mono10, AKN_THEME_TEXT_X, 116,
                               "SVC feaa len=13 10ec036578616d70..", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail3", &gfx_font_mono10, AKN_THEME_TEXT_X, 128,
                               "BEACON eddystone-url", AKN_THEME_ACTIVE, AKN_THEME_BG);
    press(AKN_KEY_BACK);

    /* Device 4: 128-bit UUID list and no local name. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_text("detail4", &gfx_font_mono10, AKN_THEME_TEXT_X, 44, "NAME -",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail4", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "UUID128 000102030405060708090a0b0c..", AKN_THEME_FG,
                               AKN_THEME_BG);
    ui_port_narrow_assert_text("detail4", &gfx_font_mono10, AKN_THEME_TEXT_X, 128, "BEACON -",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_BACK);

    /* Device 5: Eddystone-UID. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("beacon=eddystone-uid"));
    ui_port_narrow_assert_text("detail5", &gfx_font_mono10, AKN_THEME_TEXT_X, 116,
                               "SVC feaa len=22 00f0000102030405..", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("detail5", &gfx_font_mono10, AKN_THEME_TEXT_X, 128,
                               "BEACON eddystone-uid", AKN_THEME_ACTIVE, AKN_THEME_BG);
    press(AKN_KEY_BACK);

    /* Spam row -> setup. Defaults: adv flood, no preset, 250 ms, 5 s, 32. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    ui_port_narrow_assert_inside("setup", true);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "adv flood", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Preset", "-", false, false);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Interval", "250ms", false, false);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Duration", "5s", false, false);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Burst", "32", false, false);
    ui_port_narrow_assert_row("setup", 5, AKN_THEME_TEXT_X, "Start spam", "OK", false, false);
    ui_port_narrow_assert_text("setup", &gfx_font_mono10, AKN_THEME_TEXT_X, 228,
                               "scan stops while TX runs", AKN_THEME_FG, AKN_THEME_BG);

    /* Cycle the mode, choose the Eddystone preset B, 100 ms, 10 s, burst 16. */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "uuid spam", true, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "adv flood", true, false);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 0, AKN_THEME_TEXT_X, "Mode", "eddystone", true, false);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Preset", "A", false, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 1, AKN_THEME_TEXT_X, "Preset", "B", true, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 2, AKN_THEME_TEXT_X, "Interval", "100ms", true, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("setup", 3, AKN_THEME_TEXT_X, "Duration", "10s", true, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("setup", 4, AKN_THEME_TEXT_X, "Burst", "16", true, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);

    ui_port_narrow_assert_dialog(
        "confirm", "Start BLE spam?",
        "mode eddystone rate 100ms\nburst 16 duration 10s\n"
        "TX while scanning is not possible",
        "OK: confirm  BACK: cancel");
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "ble: confirm mode=eddystone rate=100 duration=10000 burst=16"));

    press(AKN_KEY_OK); /* explicit confirmation */
    TEST_ASSERT_EQUAL_INT(1, ui_port_ble_stops()); /* scan stopped before TX */
    TEST_ASSERT_FALSE(ui_port_ble_running());
    TEST_ASSERT_TRUE(ui_port_ble_tick_running());
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_ble_attack_starts()); /* starts at first tick */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "ble: start mode=eddystone rate=100 duration=10000 burst=16"));
    ui_port_narrow_assert_inside("running", true);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "SPAM EDDYSTONE", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "rate=100ms burst=16", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "sent=0 elapsed=0.0s rem=10.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "scan off: TX owns radio", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "BACK stops now", AKN_THEME_FG, AKN_THEME_BG);

    publish_tick(3000000u); /* first payload: Eddystone-URL preset B */
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_attack_starts());
    TEST_ASSERT_TRUE(ui_port_ble_attack_active());
    TEST_ASSERT_EQUAL_UINT16(160u, ui_port_ble_adv_last_itvl_units());
    TEST_ASSERT_EQUAL_UINT32(10000u, ui_port_ble_adv_last_duration_ms());
    const uint8_t *ad = ui_port_ble_adv_last();
    TEST_ASSERT_EQUAL_UINT8(0x02u, ad[0]);
    TEST_ASSERT_EQUAL_UINT8(0x01u, ad[1]);
    TEST_ASSERT_EQUAL_UINT8(0x06u, ad[2]);
    TEST_ASSERT_EQUAL_UINT8(0x16u, ad[4]);
    TEST_ASSERT_EQUAL_HEX8(0xAAu, ad[5]);
    TEST_ASSERT_EQUAL_HEX8(0xFEu, ad[6]);
    TEST_ASSERT_EQUAL_HEX8(0x10u, ad[7]);
    TEST_ASSERT_EQUAL_HEX8(0xF4u, ad[8]); /* preset B tx power -12 */
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "sent=1 elapsed=0.0s rem=10.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* 200 ms later: second payload (Eddystone-UID) replaces the first. */
    publish_tick(3200000u);
    TEST_ASSERT_EQUAL_UINT(2u, ui_port_ble_attack_starts());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_attack_stops());
    TEST_ASSERT_TRUE(ui_port_ble_attack_active());
    ui_port_narrow_assert_text("running", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "sent=2 elapsed=0.2s rem=9.8s", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* BACK stops immediately, TX closes and the passive scan resumes. */
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_ble_attack_active());
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    TEST_ASSERT_TRUE(ui_port_ble_running());
    TEST_ASSERT_EQUAL_INT(2, ui_port_ble_starts());
    TEST_ASSERT_EQUAL_INT(1, ui_port_ble_stops());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: stop reason=user sent=2 elapsed=200 remaining=9800"));
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: scan resumed"));
    ui_port_narrow_assert_inside("stopped", true);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "SPAM EDDYSTONE", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "STOPPED: user",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "rate=100ms burst=16", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "sent=2 elapsed=0.2s rem=9.8s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "OK/BACK: scanner", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "passive scan resumed", AKN_THEME_FG, AKN_THEME_BG);

    /* Late tick after stop sends nothing; OK returns to the scanner. */
    publish_tick(4000000u);
    TEST_ASSERT_EQUAL_UINT(2u, ui_port_ble_attack_starts());
    press(AKN_KEY_OK);
    ui_port_narrow_assert_text("scan2", &gfx_font_mono10, AKN_THEME_TEXT_X, 228, "scan: passive",
                               AKN_THEME_FG, AKN_THEME_BG);

    /* Leaving the app stops the passive scan too. */
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_ble_running());
    TEST_ASSERT_EQUAL_INT(2, ui_port_ble_stops());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: closed"));
    assert_no_identifiers();
}

static void test_duration_end_error_and_exit(void)
{
    begin();
    go_spam_row();

    /* Defaults: adv flood, 250 ms, 5 s, burst 32. */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog(
        "confirm_default", "Start BLE spam?",
        "mode adv flood rate 250ms\nburst 32 duration 5s\n"
        "TX while scanning is not possible",
        "OK: confirm  BACK: cancel");
    press(AKN_KEY_OK);

    publish_tick(3000000u);
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_attack_starts());
    TEST_ASSERT_TRUE(ui_port_ble_attack_active());
    TEST_ASSERT_EQUAL_UINT16(400u, ui_port_ble_adv_last_itvl_units()); /* 250 ms */

    /* Duration end: done at 5 s, TX closes and scan resumes. */
    publish_tick(8000000u);
    TEST_ASSERT_FALSE(ui_port_ble_attack_active());
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    TEST_ASSERT_TRUE(ui_port_ble_running());
    TEST_ASSERT_EQUAL_INT(2, ui_port_ble_starts());
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_attack_starts());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: stop reason=done sent=1 elapsed=5000 remaining=0"));
    ui_port_narrow_assert_text("done", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "STOPPED: done",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("done", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "sent=1 elapsed=5.0s rem=0.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Back to the scanner (the spam row stays selected) and open setup again. */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);

    /* TX start failure at 9 s (the 1 s cool-down exactly elapsed). */
    hal_host_set_now_us(9000000u);
    ui_port_ble_attack_fail_start(AKN_ERR_IO);
    press(AKN_KEY_OK); /* confirm dialog and explicit confirmation */
    publish_tick(9000000u);
    TEST_ASSERT_FALSE(ui_port_ble_attack_active());
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    TEST_ASSERT_TRUE(ui_port_ble_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: tx failed: I/O error"));
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: stop reason=error sent=0 elapsed=0 remaining=5000"));
    ui_port_narrow_assert_text("error", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "STOPPED: error", AKN_THEME_ERROR, AKN_THEME_BG);

    /* Recover and exit the app while running (long BACK): everything stops. */
    ui_port_ble_attack_fail_start(AKN_OK);
    press(AKN_KEY_OK); /* stopped -> scanner */
    press(AKN_KEY_OK); /* spam row -> setup */
    for (int i = 0; i < 5; i++) {
        press(AKN_KEY_DOWN);
    }
    hal_host_set_now_us(10000000u);
    press(AKN_KEY_OK); /* confirm dialog */
    press(AKN_KEY_OK); /* confirm */
    publish_tick(10000000u);
    TEST_ASSERT_TRUE(ui_port_ble_attack_active());
    TEST_ASSERT_TRUE(ui_port_ble_tick_running());
    const int starts_before = ui_port_ble_starts();
    ui_port_key(AKN_KEY_BACK, AKN_KEY_LONG);
    frame();
    TEST_ASSERT_FALSE(ui_port_ble_attack_active());
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    TEST_ASSERT_FALSE(ui_port_ble_running());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: stop reason=user sent=1"));
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: closed"));
    TEST_ASSERT_TRUE(ui_port_ble_starts() == starts_before); /* no scan restart on exit */
    assert_no_identifiers();
}


static void make_gatt_model(akn_gatt_model_t *m)
{
    akn_gatt_model_init(m);
    akn_gatt_uuid_t u;
    akn_gatt_uuid_from_u16(&u, 0x1800u);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_service(m, &u, 0x0001u, 0x0009u));
    akn_gatt_uuid_from_u16(&u, 0x2A00u);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_char(m, 0u, &u, 0x0003u, 0x0004u,
                                                      AKN_GATT_PROP_READ | AKN_GATT_PROP_WRITE));
    akn_gatt_uuid_from_u16(&u, 0x2A01u);
    TEST_ASSERT_EQUAL(AKN_OK,
                      akn_gatt_model_add_char(m, 0u, &u, 0x0005u, 0x0006u, AKN_GATT_PROP_READ));
    akn_gatt_uuid_from_u16(&u, 0x2A02u);
    TEST_ASSERT_EQUAL(AKN_OK,
                      akn_gatt_model_add_char(m, 0u, &u, 0x0007u, 0x0008u, AKN_GATT_PROP_WRITE));
    akn_gatt_uuid_from_u16(&u, 0x180Fu);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_service(m, &u, 0x000Au, 0x000Fu));
    akn_gatt_uuid_from_u16(&u, 0x2A19u);
    TEST_ASSERT_EQUAL(AKN_OK, akn_gatt_model_add_char(
                                  m, 1u, &u, 0x000Bu, 0x000Cu,
                                  AKN_GATT_PROP_READ | AKN_GATT_PROP_NOTIFY));
}

static void gatt_text(const char *screen, int16_t y, const char *text, uint16_t fg)
{
    ui_port_narrow_assert_text(screen, &gfx_font_mono10, AKN_THEME_TEXT_X, y, text, fg,
                               AKN_THEME_BG);
}

static void test_gatt_explore_read_and_disconnect(void)
{
    akn_gatt_model_t model;
    make_gatt_model(&model);
    begin();
    ui_port_ble_gatt_set_model(&model);

    /* Device 1 detail -> explicit GATT connect confirmation naming the target. */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt confirm dev=1 type=1"));
    ui_port_narrow_assert_dialog(
        "gatt_confirm", "Connect to BLE device?",
        "connect to 55:44:33:22:11:00\nowned/target device only\n"
        "scan stops while connected",
        "OK: confirm  BACK: cancel");
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_ble_gatt_connects());
    TEST_ASSERT_TRUE(ui_port_ble_running());

    /* Cancelling the dialog leaves the scanner untouched. */
    press(AKN_KEY_BACK);
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_ble_gatt_connects());
    TEST_ASSERT_TRUE(ui_port_ble_running());

    press(AKN_KEY_OK); /* dialog again */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_gatt_connects());
    TEST_ASSERT_EQUAL_INT(1, ui_port_ble_stops());
    TEST_ASSERT_FALSE(ui_port_ble_running());
    TEST_ASSERT_TRUE(ui_port_ble_tick_running());
    TEST_ASSERT_EQUAL_UINT8(1u, ui_port_ble_gatt_last_addr_type());
    const uint8_t *addr = ui_port_ble_gatt_last_addr();
    static const uint8_t want_addr[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_addr, addr, 6u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt connect started type=1"));

    ui_port_narrow_assert_inside("connecting", true);
    gatt_text("connecting", 20, "GATT CONNECT", AKN_THEME_ACCENT);
    gatt_text("connecting", 32, "ADDR 55:44:33:22:11:00", AKN_THEME_FG);
    gatt_text("connecting", 44, "TYPE random", AKN_THEME_FG);
    gatt_text("connecting", 56, "CONNECTING...", AKN_THEME_ACTIVE);
    gatt_text("connecting", 68, "timeout 10s", AKN_THEME_FG);
    gatt_text("connecting", 80, "scan off while connected", AKN_THEME_FG);
    gatt_text("connecting", 228, "BACK: cancel", AKN_THEME_FG);

    ui_port_ble_gatt_step_discovering();
    publish_tick(3000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt connected"));
    gatt_text("discovering", 20, "GATT DISCOVER", AKN_THEME_ACCENT);
    gatt_text("discovering", 56, "DISCOVERING services...", AKN_THEME_ACTIVE);

    ui_port_ble_gatt_step_ready();
    publish_tick(3000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt ready services=2 chrs=4"));
    gatt_text("services", 20, "GATT services=2", AKN_THEME_ACCENT);
    ui_port_narrow_assert_text("services", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "0x1800",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("services", &gfx_font_mono10, AKN_THEME_TEXT_X, 42,
                               "h=0001-0009 n=3", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    gatt_text("services", 56, "0x180f", AKN_THEME_FG);
    gatt_text("services", 66, "h=000a-000f n=1", AKN_THEME_FG);
    gatt_text("services", 228, "OK: chars  BACK: disconnect", AKN_THEME_FG);

    /* Service list navigation selects the second service, then back. */
    press(AKN_KEY_DOWN);
    ui_port_narrow_assert_text("services2", &gfx_font_mono10, AKN_THEME_TEXT_X, 56, "0x180f",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("services2", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "0x1800",
                               AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_UP);

    press(AKN_KEY_OK); /* service 0 -> characteristics */
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt service sel=0 chrs=3"));
    gatt_text("chars", 20, "SVC 0 chrs=3", AKN_THEME_ACCENT);
    ui_port_narrow_assert_text("chars", &gfx_font_mono10, AKN_THEME_TEXT_X, 32, "0x2a00",
                               AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    ui_port_narrow_assert_text("chars", &gfx_font_mono10, AKN_THEME_TEXT_X, 42,
                               "h=0004 READ WRITE", AKN_THEME_SEL_FG, AKN_THEME_SEL_BG);
    gatt_text("chars", 56, "0x2a01", AKN_THEME_FG);
    gatt_text("chars", 66, "h=0006 READ", AKN_THEME_FG);
    gatt_text("chars", 80, "0x2a02", AKN_THEME_FG);
    gatt_text("chars", 90, "h=0008 WRITE", AKN_THEME_FG);
    gatt_text("chars", 228, "OK: detail  BACK: services", AKN_THEME_FG);

    press(AKN_KEY_OK); /* char detail */
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt char props=10"));
    gatt_text("char", 20, "CHARACTERISTIC", AKN_THEME_ACCENT);
    gatt_text("char", 32, "UUID 0x2a00", AKN_THEME_FG);
    gatt_text("char", 44, "HANDLE def=0003 val=0004", AKN_THEME_FG);
    gatt_text("char", 56, "PROPS READ WRITE", AKN_THEME_FG);
    gatt_text("char", 228, "OK: read  BACK: chars", AKN_THEME_FG);

    /* Read is explicit: a confirmation dialog names the handle first. */
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("read_confirm", "Read characteristic?",
                                 "handle=0x0004\nexplicit read only",
                                 "OK: confirm  BACK: cancel");
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_ble_gatt_reads());
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt read confirm handle=4"));
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt read start handle=4"));
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_gatt_reads());
    TEST_ASSERT_EQUAL_UINT16(0x0004u, ui_port_ble_gatt_last_read_handle());
    gatt_text("reading", 68, "READING...", AKN_THEME_ACTIVE);

    static const uint8_t ch_value[3] = {0x41u, 0x4Bu, 0x4Eu};
    ui_port_ble_gatt_step_read(true, 0x0004u, ch_value, sizeof ch_value);
    publish_tick(3000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt read result ok=1 handle=4 len=3 data=414b4e"));
    gatt_text("read_done", 68, "VAL 414b4e", AKN_THEME_ACTIVE);

    /* Write-only characteristic: no read started, explicit refusal. */
    press(AKN_KEY_BACK); /* char -> chars */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* char 2 */
    gatt_text("char_write", 32, "UUID 0x2a02", AKN_THEME_FG);
    gatt_text("char_write", 44, "HANDLE def=0007 val=0008", AKN_THEME_FG);
    gatt_text("char_write", 56, "PROPS WRITE", AKN_THEME_FG);
    gatt_text("char_write", 228, "no READ prop  BACK: chars", AKN_THEME_FG);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt read refused no-read"));
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_gatt_reads());
    press(AKN_KEY_OK); /* close alert */

    /* BACK disconnects cleanly, then BACK returns to the scanner and scan resumes. */
    press(AKN_KEY_BACK); /* chars */
    press(AKN_KEY_BACK); /* services */
    press(AKN_KEY_BACK); /* disconnect */
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt disconnect reason=user"));
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_gatt_cancels());
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    gatt_text("disconnected", 20, "GATT DISCONNECTED", AKN_THEME_ACCENT);
    gatt_text("disconnected", 32, "REASON user", AKN_THEME_FG);
    gatt_text("disconnected", 44, "closed by user", AKN_THEME_FG);
    gatt_text("disconnected", 228, "OK/BACK: scanner", AKN_THEME_FG);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt closed"));
    TEST_ASSERT_TRUE(ui_port_ble_running());
    TEST_ASSERT_EQUAL_INT(2, ui_port_ble_starts());
    assert_no_identifiers();
}

static void test_gatt_timeout_cancel_and_errors(void)
{
    akn_gatt_model_t model;
    make_gatt_model(&model);
    begin();
    ui_port_ble_gatt_set_model(&model);

    /* Synchronous connect failure: alert and scan resume, no tick left running. */
    ui_port_ble_gatt_fail_connect(AKN_ERR_IO);
    press(AKN_KEY_OK); /* detail */
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm -> fail */
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_gatt_connects());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt connect failed: I/O error"));
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    TEST_ASSERT_TRUE(ui_port_ble_running());
    press(AKN_KEY_OK); /* close alert */

    /* BACK while CONNECTING cancels immediately. */
    ui_port_ble_gatt_fail_connect(AKN_OK);
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_EQUAL_UINT(2u, ui_port_ble_gatt_connects());
    TEST_ASSERT_TRUE(ui_port_ble_tick_running());
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt disconnect reason=user"));
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_gatt_cancels());
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    gatt_text("user_cancel", 20, "GATT DISCONNECTED", AKN_THEME_ACCENT);
    gatt_text("user_cancel", 32, "REASON user", AKN_THEME_FG);
    gatt_text("user_cancel", 44, "closed by user", AKN_THEME_FG);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_ble_running());
    TEST_ASSERT_EQUAL_INT(3, ui_port_ble_starts());

    /* Connect timeout after 10 s (10000 ms), not one ms before. */
    press(AKN_KEY_OK); /* detail */
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_EQUAL_UINT(3u, ui_port_ble_gatt_connects());
    publish_tick(12999000u);
    TEST_ASSERT_FALSE(ui_port_log_contains("gatt timeout"));
    publish_tick(13000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt timeout state=connecting"));
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt disconnect reason=timeout"));
    TEST_ASSERT_EQUAL_UINT(2u, ui_port_ble_gatt_cancels());
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    gatt_text("timeout_connecting", 20, "GATT DISCONNECTED", AKN_THEME_ACCENT);
    gatt_text("timeout_connecting", 32, "REASON timeout", AKN_THEME_FG);
    gatt_text("timeout_connecting", 44, "timed out", AKN_THEME_ERROR);
    press(AKN_KEY_OK); /* leave to scanner */
    TEST_ASSERT_TRUE(ui_port_ble_running());

    /* Discovery timeout after 10 s once connected. */
    press(AKN_KEY_OK); /* detail */
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    TEST_ASSERT_EQUAL_UINT(4u, ui_port_ble_gatt_connects());
    ui_port_ble_gatt_step_discovering();
    publish_tick(13000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt connected"));
    gatt_text("discover_timeout", 20, "GATT DISCOVER", AKN_THEME_ACCENT);
    gatt_text("discover_timeout", 56, "DISCOVERING services...", AKN_THEME_ACTIVE);
    publish_tick(23000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt timeout state=discovering"));
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt disconnect reason=timeout"));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_ble_running());

    /* Remote disconnect while READY is reported and the tick stops. */
    press(AKN_KEY_OK); /* detail */
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    ui_port_ble_gatt_step_discovering();
    publish_tick(23000000u);
    ui_port_ble_gatt_step_ready();
    publish_tick(23000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt ready services=2 chrs=4"));
    ui_port_ble_gatt_step_disconnect(AKN_GATT_PORT_REASON_REMOTE);
    publish_tick(23000000u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: gatt disconnect reason=remote"));
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    gatt_text("remote", 20, "GATT DISCONNECTED", AKN_THEME_ACCENT);
    gatt_text("remote", 32, "REASON remote", AKN_THEME_FG);
    gatt_text("remote", 44, "device disconnected", AKN_THEME_FG);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_ble_running());
    assert_no_identifiers();
}

static void test_conn_flood_setup_run_stop(void)
{
    begin();
    press(AKN_KEY_OK); /* device 1 detail */
    press(AKN_KEY_RIGHT); /* conn flood setup for the selected device */
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "ble: conn setup dev=1 type=1 interval=1000 timeout=2000 duration=5 attempts=10"));
    ui_port_narrow_assert_row("conn_setup", 0, AKN_THEME_TEXT_X, "Interval", "1000ms", true, false);
    ui_port_narrow_assert_row("conn_setup", 1, AKN_THEME_TEXT_X, "Timeout", "2000ms", false, false);
    ui_port_narrow_assert_row("conn_setup", 2, AKN_THEME_TEXT_X, "Duration", "5s", false, false);
    ui_port_narrow_assert_row("conn_setup", 3, AKN_THEME_TEXT_X, "Attempts", "10", false, false);
    ui_port_narrow_assert_row("conn_setup", 4, AKN_THEME_TEXT_X, "Start flood", "OK", false,
                              false);
    ui_port_narrow_assert_text("conn_setup", &gfx_font_mono10, AKN_THEME_TEXT_X, 204,
                               "target 55:44:33:22:11:00", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_setup", &gfx_font_mono10, AKN_THEME_TEXT_X, 216,
                               "owned device only", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_setup", &gfx_font_mono10, AKN_THEME_TEXT_X, 228,
                               "scan stops during flood", AKN_THEME_FG, AKN_THEME_BG);

    /* Adjust interval 1000 -> 2000 -> 500 -> 1000 ms, timeout 2000 -> 1000 ms. */
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("conn_setup", 0, AKN_THEME_TEXT_X, "Interval", "2000ms", true, false);
    press(AKN_KEY_RIGHT);
    ui_port_narrow_assert_row("conn_setup", 0, AKN_THEME_TEXT_X, "Interval", "3000ms", true, false);
    press(AKN_KEY_LEFT);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("conn_setup", 0, AKN_THEME_TEXT_X, "Interval", "1000ms", true, false);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_LEFT);
    ui_port_narrow_assert_row("conn_setup", 1, AKN_THEME_TEXT_X, "Timeout", "1000ms", true, false);

    /* Cancel from the confirmation leaves everything idle. */
    for (int i = 0; i < 3; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK);
    ui_port_narrow_assert_dialog("conn_confirm", "Start conn flood?",
                                 "target 55:44:33:22:11:00\nowned device only\n"
                                 "int 1000ms t/o 1000ms\ndur 5s max 10\n"
                                 "scan stops during flood",
                                 "OK: confirm  BACK: cancel");
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "ble: conn confirm dev=1 type=1 interval=1000 timeout=1000 duration=5000 attempts=10"));
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: conn start cancelled"));
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_ble_conn_attempts());
    TEST_ASSERT_TRUE(ui_port_ble_running());
    ui_port_narrow_assert_row("conn_setup", 4, AKN_THEME_TEXT_X, "Start flood", "OK", true, false);

    /* Confirm and run: scan stops, first attempt starts on the first tick. */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_EQUAL_INT(1, ui_port_ble_stops()); /* scan stopped before the flood */
    TEST_ASSERT_FALSE(ui_port_ble_running());
    TEST_ASSERT_TRUE(ui_port_ble_tick_running());
    TEST_ASSERT_EQUAL_UINT(0u, ui_port_ble_conn_attempts());
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "ble: conn start dev=1 type=1 interval=1000 timeout=1000 duration=5000 attempts=10"));
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "CONN FLOOD 55:44:33:22:11:00", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 32,
                               "owned device only", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "attempts=0 ok=0 err=0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "elapsed=0.0s rem=5.0s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 68,
                               "int=1000ms t/o=1000ms", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 80,
                               "scan off: conn owns radio", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "BACK stops now", AKN_THEME_FG, AKN_THEME_BG);

    publish_tick(3000000u); /* first attempt starts */
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_conn_attempts());
    TEST_ASSERT_TRUE(ui_port_ble_conn_active());
    TEST_ASSERT_EQUAL_UINT8(1u, ui_port_ble_conn_last_addr_type());
    TEST_ASSERT_EQUAL_UINT32(1000u, ui_port_ble_conn_last_timeout_ms());
    static const uint8_t want_addr[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_addr, ui_port_ble_conn_last_addr(), 6u);
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: conn start dev=1 type=1 interval=1000 timeout=1000 "
                                          "duration=5000 attempts=10"));
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "attempts=1 ok=0 err=0", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* Connected result at 3.6 s; next attempt waits one interval (4.6 s). */
    ui_port_ble_conn_step_result(AKN_GATT_CONN_RESULT_CONNECTED);
    publish_tick(3600000u);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "attempts=1 ok=1 err=0", AKN_THEME_ACTIVE, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 56,
                               "elapsed=0.6s rem=4.4s", AKN_THEME_ACTIVE, AKN_THEME_BG);
    publish_tick(4599999u);
    TEST_ASSERT_EQUAL_UINT(1u, ui_port_ble_conn_attempts());
    publish_tick(4600000u);
    TEST_ASSERT_EQUAL_UINT(2u, ui_port_ble_conn_attempts());
    ui_port_ble_conn_step_result(AKN_GATT_CONN_RESULT_FAILED);
    publish_tick(4700000u);
    ui_port_narrow_assert_text("conn_run", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "attempts=2 ok=1 err=1", AKN_THEME_ACTIVE, AKN_THEME_BG);

    /* BACK stops immediately, cancels the attempt and resumes the passive scan. */
    publish_tick(5700000u);
    TEST_ASSERT_EQUAL_UINT(3u, ui_port_ble_conn_attempts());
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_ble_conn_cancels() >= 1u);
    TEST_ASSERT_FALSE(ui_port_ble_conn_active());
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    TEST_ASSERT_TRUE(ui_port_ble_running());
    TEST_ASSERT_EQUAL_INT(2, ui_port_ble_starts());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: conn stop reason=user attempts=3 connected=1 "
                                          "errors=1 elapsed=2700 remaining=2300"));
    ui_port_narrow_assert_text("conn_stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 20,
                               "CONN FLOOD 55:44:33:22:11:00", AKN_THEME_ACCENT, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "STOPPED: user", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 92,
                               "OK/BACK: scanner", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("conn_stopped", &gfx_font_mono10, AKN_THEME_TEXT_X, 104,
                               "passive scan resumed", AKN_THEME_FG, AKN_THEME_BG);
    press(AKN_KEY_OK); /* back to scanner */
    TEST_ASSERT_TRUE(ui_port_ble_running());
    assert_no_identifiers();
}

static void test_conn_flood_done_and_exit(void)
{
    begin();
    press(AKN_KEY_OK); /* detail */
    press(AKN_KEY_RIGHT); /* setup */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN);
    }
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm, starts at clock 3.0 s */
    TEST_ASSERT_TRUE(ui_port_ble_tick_running());

    /* Chain a connected result; the duration ends the run at 8.0 s. */
    publish_tick(3000000u);
    ui_port_ble_conn_step_result(AKN_GATT_CONN_RESULT_CONNECTED);
    publish_tick(3100000u);
    publish_tick(8000000u);
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    TEST_ASSERT_TRUE(ui_port_ble_running());
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "ble: conn stop reason=done attempts=1 connected=1 errors=0 elapsed=5000 remaining=0"));
    ui_port_narrow_assert_text("conn_done", &gfx_font_mono10, AKN_THEME_TEXT_X, 44,
                               "STOPPED: done", AKN_THEME_FG, AKN_THEME_BG);

    /* Restart through scanner -> detail -> setup, then leave while running. */
    press(AKN_KEY_BACK); /* stopped -> scanner */
    press(AKN_KEY_OK);   /* device 1 detail */
    press(AKN_KEY_RIGHT); /* conn setup */
    for (int i = 0; i < 4; i++) {
        press(AKN_KEY_DOWN);
    }
    hal_host_set_now_us(9000000u); /* past the 1 s restart cool-down */
    press(AKN_KEY_OK); /* dialog */
    press(AKN_KEY_OK); /* confirm */
    publish_tick(9000000u);
    TEST_ASSERT_TRUE(ui_port_ble_conn_active());
    ui_port_key(AKN_KEY_BACK, AKN_KEY_LONG);
    frame();
    TEST_ASSERT_FALSE(ui_port_ble_tick_running());
    TEST_ASSERT_FALSE(ui_port_ble_conn_active());
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: conn stop reason=user attempts=1"));
    TEST_ASSERT_TRUE(ui_port_log_contains("ble: closed"));
    assert_no_identifiers();
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_scanner_detail_and_spam_run);
    RUN_TEST(test_duration_end_error_and_exit);
    RUN_TEST(test_gatt_explore_read_and_disconnect);
    RUN_TEST(test_gatt_timeout_cancel_and_errors);
    RUN_TEST(test_conn_flood_setup_run_stop);
    RUN_TEST(test_conn_flood_done_and_exit);
    return UNITY_END();
}
