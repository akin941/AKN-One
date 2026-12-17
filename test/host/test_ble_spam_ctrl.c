/*
 * test_ble_spam_ctrl.c — pure BLE advertising-spam controller, presets and
 * policy/arbiter integration (TASKS.md AKN-0011 AC 1–4, ADR-0061): exact
 * payload vectors for every mode (adv flood, UUID spam, name spoof, iBeacon,
 * Eddystone URL/UID), preset defaults, policy clamping/rate/cool-down,
 * scan-vs-TX mutual exclusion, duration/burst/user/TX-error stops and
 * deterministic timestamps. Pure core; no ESP-IDF.
 */
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "akn_ble_attack.h"
#include "ble_adv.h"
#include "ble_spam_ctrl.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

typedef struct {
    uint32_t calls;
    uint8_t last[AKN_BLE_ADV_MAX];
    size_t last_len;
    uint16_t interval_ms;
    uint8_t burst;
    akn_err_t ret;
} tx_rec_t;

static akn_err_t rec_tx(void *ctx, const ble_adv_effective_t *eff, const uint8_t *ad, size_t len)
{
    tx_rec_t *r = ctx;
    if (r->ret != AKN_OK) {
        return r->ret;
    }
    r->calls++;
    r->last_len = len;
    memcpy(r->last, ad, len);
    r->interval_ms = eff->interval_ms;
    r->burst = eff->burst;
    return AKN_OK;
}

static ble_spam_cfg_t cfg_for(ble_spam_mode_t mode, uint16_t interval_ms, uint32_t duration_ms,
                              uint8_t burst)
{
    ble_spam_cfg_t c;
    ble_spam_cfg_default(&c, mode);
    c.req.interval_ms = interval_ms;
    c.req.duration_ms = duration_ms;
    c.req.burst = burst;
    return c;
}

static void test_preset_defaults(void)
{
    ble_spam_cfg_t c;
    ble_spam_cfg_default(&c, BLE_SPAM_MODE_IBEACON);
    TEST_ASSERT_EQUAL(BLE_SPAM_MODE_IBEACON, c.mode);
    TEST_ASSERT_EQUAL_UINT16(250u, c.req.interval_ms);
    TEST_ASSERT_EQUAL_UINT32(5000u, c.req.duration_ms);
    TEST_ASSERT_EQUAL_UINT8(32u, c.req.burst);
    TEST_ASSERT_EQUAL_UINT8(0x01u, c.ibeacon_uuid[0]);
    TEST_ASSERT_EQUAL_UINT8(0x10u, c.ibeacon_uuid[15]);
    TEST_ASSERT_EQUAL_UINT16(1u, c.ibeacon_major);
    TEST_ASSERT_EQUAL_UINT16(1u, c.ibeacon_minor);
    TEST_ASSERT_EQUAL_INT8(-20, c.ibeacon_tx);
    TEST_ASSERT_EQUAL_STRING("https://example.com/", c.eddystone_url);
    TEST_ASSERT_EQUAL_UINT8(0u, c.eddystone_ns[0]);
    TEST_ASSERT_EQUAL_UINT8(9u, c.eddystone_ns[9]);
    TEST_ASSERT_EQUAL_UINT8(0xA0u, c.eddystone_instance[0]);
    TEST_ASSERT_EQUAL_UINT8(0xA5u, c.eddystone_instance[5]);
    TEST_ASSERT_EQUAL_UINT32(BLE_SPAM_DEFAULT_SEED, c.seed);
    TEST_ASSERT_EQUAL_STRING("adv_flood", ble_spam_mode_str(BLE_SPAM_MODE_ADV_FLOOD));
    TEST_ASSERT_EQUAL_STRING("uuid_spam", ble_spam_mode_str(BLE_SPAM_MODE_UUID_SPAM));
    TEST_ASSERT_EQUAL_STRING("name_spoof", ble_spam_mode_str(BLE_SPAM_MODE_NAME_SPOOF));
    TEST_ASSERT_EQUAL_STRING("ibeacon", ble_spam_mode_str(BLE_SPAM_MODE_IBEACON));
    TEST_ASSERT_EQUAL_STRING("eddystone", ble_spam_mode_str(BLE_SPAM_MODE_EDDYSTONE));
    ble_spam_cfg_default(NULL, BLE_SPAM_MODE_IBEACON);
}

static void test_uuid_spam_vectors(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    ble_spam_cfg_t c = cfg_for(BLE_SPAM_MODE_UUID_SPAM, 250, 5000, 32);

    size_t n = ble_spam_build_payload(&c, 0u, 0u, out, sizeof out);
    static const uint8_t want16[] = {0x02, 0x01, 0x06, 0x07, 0x03,
                                     0x0F, 0x18, 0x0A, 0x18, 0x0D, 0x18};
    TEST_ASSERT_EQUAL_UINT32(sizeof want16, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want16, out, sizeof want16);

    n = ble_spam_build_payload(&c, 1u, 0u, out, sizeof out);
    static const uint8_t want128[] = {
        0x02, 0x01, 0x06, 0x11, 0x07, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55,
        0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF,
    };
    TEST_ASSERT_EQUAL_UINT32(sizeof want128, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want128, out, sizeof want128);

    /* The next 16-bit group rotates. */
    n = ble_spam_build_payload(&c, 2u, 0u, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT8(0x1Au, out[5]);
    TEST_ASSERT_EQUAL_UINT8(0x09u, out[7]);
    TEST_ASSERT_EQUAL_UINT32(11u, (uint32_t)n);
}

static void test_name_spoof_and_flood_vectors(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    ble_spam_cfg_t c = cfg_for(BLE_SPAM_MODE_NAME_SPOOF, 250, 5000, 32);
    size_t n = ble_spam_build_payload(&c, 0u, 0u, out, sizeof out);
    static const uint8_t want[] = {0x02, 0x01, 0x06, 0x0B, 0x09, 'A', 'k',  'n',  ' ', 'S',
                                   'e',  'n',  's',  'o',  'r'};
    TEST_ASSERT_EQUAL_UINT32(sizeof want, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, out, sizeof want);

    /* The second name differs and stays neutral (no real brands). */
    n = ble_spam_build_payload(&c, 1u, 0u, out, sizeof out);
    TEST_ASSERT_EQUAL_MEMORY("Lab Beacon", out + 5, 10u);
    TEST_ASSERT_EQUAL_UINT32(15u, (uint32_t)n);

    /* ADV_FLOOD: deterministic for a fixed RNG, parseable, and changes with RNG. */
    c = cfg_for(BLE_SPAM_MODE_ADV_FLOOD, 250, 5000, 32);
    uint8_t a[AKN_BLE_ADV_MAX];
    uint8_t b[AKN_BLE_ADV_MAX];
    size_t na = ble_spam_build_payload(&c, 0u, BLE_SPAM_DEFAULT_SEED, a, sizeof a);
    size_t nb = ble_spam_build_payload(&c, 0u, BLE_SPAM_DEFAULT_SEED, b, sizeof b);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)na, (uint32_t)nb);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(a, b, na);
    TEST_ASSERT_TRUE(na > 3u);
    static const uint8_t hdr[] = {0x02, 0x01, 0x06};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(hdr, a, sizeof hdr);

    ble_adv_t parsed;
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_parse_ad(a, na, &parsed));
    TEST_ASSERT_TRUE(parsed.has_flags);
    TEST_ASSERT_EQUAL_HEX8(0x06, parsed.flags);

    /* 0x9E3779B9 % 4 == 1 (UUID128), (r >> 8) & 0xFF == 0x79 -> second UUID. */
    static const uint8_t want_flood[] = {
        0x02, 0x01, 0x06, 0x11, 0x07, 0x0F, 0x1E, 0x2D, 0x3C, 0x4B, 0x5A,
        0x69, 0x78, 0x87, 0x96, 0xA5, 0xB4, 0xC3, 0xD2, 0xE1, 0xF0,
    };
    TEST_ASSERT_EQUAL_UINT32(sizeof want_flood, (uint32_t)na);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_flood, a, sizeof want_flood);

    uint8_t other[AKN_BLE_ADV_MAX];
    size_t no = ble_spam_build_payload(&c, 0u, 0x12345678u, other, sizeof other);
    TEST_ASSERT_TRUE(no > 0u);
    TEST_ASSERT_TRUE(no != na || memcmp(a, other, no) != 0);

    /* Argument errors. */
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_spam_build_payload(NULL, 0, 0, out, sizeof out));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_spam_build_payload(&c, 0, 0, NULL, sizeof out));
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_spam_build_payload(&c, 0, 0, out, 4u));
}

static void test_ibeacon_and_eddystone_vectors(void)
{
    uint8_t out[AKN_BLE_ADV_MAX];
    ble_spam_cfg_t c = cfg_for(BLE_SPAM_MODE_IBEACON, 250, 5000, 32);
    size_t n = ble_spam_build_payload(&c, 0u, 0u, out, sizeof out);
    static const uint8_t want_ibeacon[] = {
        0x02, 0x01, 0x06, 0x1A, 0xFF, 0x4C, 0x00, 0x02, 0x15,
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
        0x00, 0x01, 0x00, 0x01, 0xEC,
    };
    TEST_ASSERT_EQUAL_UINT32(sizeof want_ibeacon, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_ibeacon, out, sizeof want_ibeacon);

    ble_adv_t parsed;
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_parse_ad(out, n, &parsed));
    TEST_ASSERT_EQUAL(BLE_BEACON_IBEACON, parsed.beacon);

    /* Custom UUID/major/minor/tx power flows into the bytes. */
    c.ibeacon_major = 0x1234u;
    c.ibeacon_minor = 0x5678u;
    c.ibeacon_tx = -59;
    c.ibeacon_uuid[0] = 0xAA;
    n = ble_spam_build_payload(&c, 0u, 0u, out, sizeof out);
    TEST_ASSERT_EQUAL_UINT8(0xAA, out[9]);
    TEST_ASSERT_EQUAL_UINT8(0x12, out[25]);
    TEST_ASSERT_EQUAL_UINT8(0x34, out[26]);
    TEST_ASSERT_EQUAL_UINT8(0x56, out[27]);
    TEST_ASSERT_EQUAL_UINT8(0x78, out[28]);
    TEST_ASSERT_EQUAL_UINT8(0xC5, out[29]);

    c = cfg_for(BLE_SPAM_MODE_EDDYSTONE, 250, 5000, 32);
    n = ble_spam_build_payload(&c, 0u, 0u, out, sizeof out);
    static const uint8_t want_url[] = {
        0x02, 0x01, 0x06, 0x0E, 0x16, 0xAA, 0xFE, 0x10, 0xEC,
        0x03, 'e',  'x',  'a',  'm',  'p',  'l',  'e',  0x06,
    };
    TEST_ASSERT_EQUAL_UINT32(sizeof want_url, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_url, out, sizeof want_url);
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_parse_ad(out, n, &parsed));
    TEST_ASSERT_EQUAL(BLE_BEACON_EDDYSTONE_URL, parsed.beacon);

    /* Odd sequence builds Eddystone-UID with the configured namespace/instance. */
    n = ble_spam_build_payload(&c, 1u, 0u, out, sizeof out);
    static const uint8_t want_uid[] = {
        0x02, 0x01, 0x06, 0x17, 0x16, 0xAA, 0xFE, 0x00, 0xEC,
        0x00, 0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08, 0x09,
        0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5, 0x00, 0x00,
    };
    TEST_ASSERT_EQUAL_UINT32(sizeof want_uid, (uint32_t)n);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want_uid, out, sizeof want_uid);
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_parse_ad(out, n, &parsed));
    TEST_ASSERT_EQUAL(BLE_BEACON_EDDYSTONE_UID, parsed.beacon);

    /* Invalid URL is refused. */
    c.eddystone_url = "ftp://upload";
    TEST_ASSERT_EQUAL_UINT32(0u, (uint32_t)ble_spam_build_payload(&c, 0u, 0u, out, sizeof out));
}

static void test_confirm_validation_and_scan_arbiter(void)
{
    ble_spam_ctrl_t c;
    ble_spam_ctrl_init(&c);
    ble_spam_cfg_t cfg = cfg_for(BLE_SPAM_MODE_UUID_SPAM, 250, 5000, 32);

    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_confirm(NULL, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_confirm(&c, NULL));
    ble_spam_cfg_t bad = cfg;
    bad.mode = (ble_spam_mode_t)99;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.req.interval_ms = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_confirm(&c, &bad));
    bad = cfg_for(BLE_SPAM_MODE_EDDYSTONE, 250, 5000, 32);
    bad.eddystone_url = "ftp://nope";
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.req.duration_ms = 500u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_confirm(&c, &bad));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_IDLE, c.state);

    /* Start before confirm is a state error. */
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, ble_spam_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_start(NULL, 0u));

    /* Scan owns the radio -> advertising is refused. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_scan_begin(&c));
    TEST_ASSERT_EQUAL(BLE_RADIO_SCAN, ble_spam_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_CONFIRMED, c.state);
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_spam_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_CONFIRMED, c.state);

    /* Scan ends; advertising starts and refuses the scan in turn. */
    ble_spam_ctrl_scan_end(&c);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_spam_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_RUNNING, c.state);
    TEST_ASSERT_EQUAL(BLE_RADIO_ADV, ble_spam_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_spam_ctrl_scan_begin(&c));
    ble_spam_ctrl_scan_end(&c);
    TEST_ASSERT_EQUAL(BLE_RADIO_ADV, ble_spam_ctrl_radio_mode(&c));

    /* User stop releases advertising ownership and records the reason. */
    TEST_ASSERT_TRUE(ble_spam_ctrl_stop_user(&c, 1000000u));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(BLE_SPAM_STOP_USER, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("user", ble_spam_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_spam_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL_UINT32(1000u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(4000u, c.remaining_ms);
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_scan_begin(&c));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_scan_begin(NULL));

    /* CONFIRMED cancelled before any TX returns to IDLE. */
    ble_spam_ctrl_scan_end(&c);
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_TRUE(ble_spam_ctrl_stop(&c, 0u, BLE_SPAM_STOP_NONE));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_IDLE, c.state);
    TEST_ASSERT_FALSE(ble_spam_ctrl_stop(&c, 0u, BLE_SPAM_STOP_USER));
}

static void test_tick_schedule_and_duration_end(void)
{
    ble_spam_ctrl_t c;
    ble_spam_ctrl_init(&c);
    ble_spam_cfg_t cfg = cfg_for(BLE_SPAM_MODE_UUID_SPAM, 250, 1000, 32);
    tx_rec_t rec = {0};
    rec.ret = AKN_OK;

    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, ble_spam_ctrl_tick(&c, 0u, rec_tx, &rec));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_UINT32(1000u, c.eff.duration_ms);
    TEST_ASSERT_EQUAL_UINT16(250u, c.eff.interval_ms);

    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, 0u, rec_tx, &rec));
    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)rec.calls);
    TEST_ASSERT_EQUAL_UINT32(1u, c.adv_sent);
    TEST_ASSERT_EQUAL_UINT16(250u, rec.interval_ms);
    static const uint8_t first[] = {0x02, 0x01, 0x06, 0x07, 0x03,
                                    0x0F, 0x18, 0x0A, 0x18, 0x0D, 0x18};
    TEST_ASSERT_EQUAL_UINT32(sizeof first, (uint32_t)rec.last_len);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(first, rec.last, sizeof first);

    /* 100 ms: not due yet, counters advance. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, 100000u, rec_tx, &rec));
    TEST_ASSERT_EQUAL_UINT32(1u, (uint32_t)rec.calls);
    TEST_ASSERT_EQUAL_UINT32(100u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(900u, c.remaining_ms);

    /* 250 ms: second payload due. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, 250000u, rec_tx, &rec));
    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)rec.calls);
    TEST_ASSERT_EQUAL_UINT32(2u, c.adv_sent);
    TEST_ASSERT_EQUAL_UINT8(0x11u, rec.last[3]); /* UUID128 AD length */

    /* Duration boundary stops with done, counters clamped, radio released. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, 1000000u, rec_tx, &rec));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(BLE_SPAM_STOP_DONE, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("done", ble_spam_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)rec.calls);
    TEST_ASSERT_EQUAL_UINT32(1000u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, c.remaining_ms);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_spam_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, ble_spam_ctrl_tick(&c, 1100000u, rec_tx, &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_tick(NULL, 0u, rec_tx, &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_tick(&c, 0u, NULL, &rec));

    /* A timestamp before start is rejected while running. */
    ble_spam_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 5000u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_spam_ctrl_tick(&c, 4999u, rec_tx, &rec));
}

static void test_burst_budget_and_unchanged_payload(void)
{
    ble_spam_ctrl_t c;
    ble_spam_ctrl_init(&c);
    tx_rec_t rec = {0};
    rec.ret = AKN_OK;

    /* UUID_SPAM changes payload each tick: burst 2 permits two configurations. */
    ble_spam_cfg_t cfg = cfg_for(BLE_SPAM_MODE_UUID_SPAM, 100, 5000, 2);
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_UINT8(2u, c.eff.burst);
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, 0u, rec_tx, &rec));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, 100000u, rec_tx, &rec));
    TEST_ASSERT_EQUAL_UINT32(2u, c.adv_sent);
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, 200000u, rec_tx, &rec));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(BLE_SPAM_STOP_BURST, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("burst", ble_spam_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(2u, (uint32_t)rec.calls);
    TEST_ASSERT_EQUAL_UINT32(200u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(4800u, c.remaining_ms);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_spam_ctrl_radio_mode(&c));

    /* An unchanged payload (iBeacon) does not consume new burst slots. */
    ble_spam_ctrl_init(&c);
    cfg = cfg_for(BLE_SPAM_MODE_IBEACON, 100, 1000, 1);
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_UINT8(1u, c.eff.burst);
    for (uint32_t t = 0u; t < 3u; t++) {
        TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, (uint64_t)t * 100000u, rec_tx, &rec));
    }
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_RUNNING, c.state);
    TEST_ASSERT_EQUAL_UINT32(3u, c.adv_sent);
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_tick(&c, 1000000u, rec_tx, &rec));
    TEST_ASSERT_EQUAL(BLE_SPAM_STOP_DONE, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(3u, c.adv_sent);
}

static void test_tx_error_and_clamped_policy(void)
{
    ble_spam_ctrl_t c;
    ble_spam_ctrl_init(&c);
    ble_spam_cfg_t cfg = cfg_for(BLE_SPAM_MODE_NAME_SPOOF, 20, 999999, 99);
    tx_rec_t rec = {0};
    rec.ret = AKN_ERR_IO;

    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_UINT16(AKN_BLE_ADV_MIN_INTERVAL_MS, c.eff.interval_ms);
    TEST_ASSERT_EQUAL_UINT32(AKN_BLE_ADV_MAX_DURATION_MS, c.eff.duration_ms);
    TEST_ASSERT_EQUAL_UINT8(AKN_BLE_ADV_MAX_BURST, c.eff.burst);

    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_IO, ble_spam_ctrl_tick(&c, 0u, rec_tx, &rec));
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(BLE_SPAM_STOP_ERROR, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("error", ble_spam_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(1u, c.tx_errors);
    TEST_ASSERT_EQUAL_UINT32(0u, c.adv_sent);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_spam_ctrl_radio_mode(&c));
}

static void test_restart_cool_down_and_start_rate(void)
{
    ble_spam_ctrl_t c;
    ble_spam_ctrl_init(&c);
    ble_spam_cfg_t cfg = cfg_for(BLE_SPAM_MODE_IBEACON, 200, 1000, 4);

    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 0u));
    TEST_ASSERT_TRUE(ble_spam_ctrl_stop_user(&c, 0u));

    /* Cool-down: refused 999 ms later, accepted at 1000 ms (arbiter kept). */
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_spam_ctrl_start(&c, 999000u));
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 1000000u)); /* start 2 */
    TEST_ASSERT_TRUE(ble_spam_ctrl_stop_user(&c, 1000000u));

    /* Exhaust the 8-start budget; the 9th is refused until the next window. */
    for (uint32_t i = 2u; i < AKN_BLE_ADV_MAX_STARTS; i++) {
        uint32_t t = i * 1000u;
        TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
        TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, (uint64_t)t * 1000u));
        TEST_ASSERT_TRUE(ble_spam_ctrl_stop_user(&c, (uint64_t)t * 1000u));
    }
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_spam_ctrl_start(&c, 8000000u));
    /* Start window is 60 s from the first start (t = 0). */
    TEST_ASSERT_EQUAL(AKN_OK, ble_spam_ctrl_start(&c, 60000000u));
    TEST_ASSERT_TRUE(ble_spam_ctrl_stop_user(&c, 60000000u));

    /* reset clears the rate history too. */
    ble_spam_ctrl_reset(&c);
    TEST_ASSERT_EQUAL(BLE_SPAM_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_spam_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL_STRING("idle", ble_spam_state_str(c.state));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_preset_defaults);
    RUN_TEST(test_uuid_spam_vectors);
    RUN_TEST(test_name_spoof_and_flood_vectors);
    RUN_TEST(test_ibeacon_and_eddystone_vectors);
    RUN_TEST(test_confirm_validation_and_scan_arbiter);
    RUN_TEST(test_tick_schedule_and_duration_end);
    RUN_TEST(test_burst_budget_and_unchanged_payload);
    RUN_TEST(test_tx_error_and_clamped_policy);
    RUN_TEST(test_restart_cool_down_and_start_rate);
    return UNITY_END();
}
