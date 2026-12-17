/*
 * test_deauth_ctrl.c — pure deauth/disassoc controller (deauth_ctrl.h,
 * TASKS.md AKN-0006, ADR-0057): confirmation validation, state transitions,
 * bounded duration (done and timeout), user stop, TX-error path, counters
 * and the exact 26-octet deauth/disassoc byte vectors it hands the callback.
 * No ESP-IDF; the clock is passed in and TX is a callback.
 */
#include <stddef.h>
#include <string.h>

#include "akn_wifi_attack.h"
#include "deauth_ctrl.h"
#include "unity.h"

static const deauth_mac_t k_bssid = {{0x00, 0x11, 0x22, 0x33, 0x44, 0x55}};
static const deauth_mac_t k_client = {{0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB}};

typedef struct {
    unsigned calls;
    akn_err_t fail_on;
    unsigned fail_at_call;
    size_t len;
    uint8_t frame[DOT11_FRAME_MAX];
} tx_rec_t;

static akn_err_t tx_cb(void *ctx, const uint8_t *frame, size_t len)
{
    tx_rec_t *r = ctx;
    r->calls++;
    if (r->fail_on != AKN_OK && r->calls == r->fail_at_call) {
        return r->fail_on;
    }
    r->len = len;
    memcpy(r->frame, frame, len);
    return AKN_OK;
}

static deauth_cfg_t make_cfg(deauth_kind_t kind, bool broadcast)
{
    deauth_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.kind = kind;
    cfg.bssid = k_bssid;
    cfg.client = k_client;
    cfg.broadcast = broadcast;
    cfg.channel = 6u;
    cfg.reason_code = 7u;
    cfg.interval_ms = 100u;
    cfg.duration_ms = 1000u;
    return cfg;
}

void setUp(void)
{}
void tearDown(void)
{}

static void test_confirm_validates_configuration(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    TEST_ASSERT_EQUAL(DEAUTH_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_STRING("idle", deauth_state_str(c.state));

    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, false);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(NULL, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, NULL));

    deauth_cfg_t bad = cfg;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad.channel = 15u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.kind = (deauth_kind_t)99;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.reason_code = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.interval_ms = DEAUTH_MIN_INTERVAL_MS - 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad.interval_ms = DEAUTH_MAX_INTERVAL_MS + 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.duration_ms = DEAUTH_MIN_DURATION_MS - 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad.duration_ms = DEAUTH_MAX_DURATION_MS + 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.bssid.a[0] = 0x01u; /* multicast BSSID */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    memset(bad.bssid.a, 0, sizeof bad.bssid.a);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.client.a[0] = 0x01u; /* multicast client */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.client = k_bssid; /* client equal to AP */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    bad = cfg;
    bad.broadcast = true;
    bad.bssid.a[0] = 0x01u; /* other multicast BSSID not accepted */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_confirm(&c, &bad));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_IDLE, c.state);

    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_CONFIRMED, c.state);
    TEST_ASSERT_EQUAL_STRING("confirmed", deauth_state_str(c.state));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_confirm(&c, &cfg));

    /* A channel-wide broadcast may carry the broadcast address as BSSID. */
    deauth_ctrl_t b;
    deauth_ctrl_init(&b);
    deauth_cfg_t bcfg = make_cfg(DEAUTH_KIND_DEAUTH, true);
    memset(bcfg.bssid.a, DOT11_BROADCAST, sizeof bcfg.bssid.a);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&b, &bcfg));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_CONFIRMED, b.state);
}

static void test_state_machine_and_stop_cancel(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, false);
    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);

    /* Cannot start or tick before confirmation. */
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_tick(&c, 0u, tx_cb, &tx));
    TEST_ASSERT_FALSE(deauth_ctrl_stop_user(&c, 0u));
    TEST_ASSERT_EQUAL(0u, tx.calls);

    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    /* Cancelling a confirmed (unstarted) run returns to IDLE, no frames. */
    TEST_ASSERT_TRUE(deauth_ctrl_stop_user(&c, 0u));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_start(&c, 0u));

    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 1000u));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_RUNNING, c.state);
    TEST_ASSERT_EQUAL_STRING("running", deauth_state_str(c.state));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_start(&c, 1000u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_confirm(&c, &cfg));

    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 1000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(1u, tx.calls);
    TEST_ASSERT_EQUAL_UINT32(1u, c.frames_sent);
    TEST_ASSERT_TRUE(deauth_ctrl_stop_user(&c, 1000u + 300000u));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(DEAUTH_STOP_USER, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("user", deauth_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(300u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(700u, c.remaining_ms);
    TEST_ASSERT_FALSE(deauth_ctrl_stop_user(&c, 2000u + 300000u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_tick(&c, 1000u + 300000u, tx_cb, &tx));

    /* A stopped controller can be re-confirmed; counters restart. */
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 5000000u));
    TEST_ASSERT_EQUAL_UINT32(0u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(0u, c.tx_calls);
    TEST_ASSERT_EQUAL_UINT32(1000u, c.remaining_ms);
    TEST_ASSERT_EQUAL(DEAUTH_STOP_NONE, c.stop_reason);
}

static void test_targeted_deauth_byte_vector(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, false);
    cfg.reason_code = 7u;
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 0u));

    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 0u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(1u, tx.calls);
    TEST_ASSERT_EQUAL(DOT11_HDR_LEN + DOT11_BODY_CODE_LEN, tx.len);

    static const uint8_t want[DOT11_HDR_LEN + DOT11_BODY_CODE_LEN] = {
        0xC0, 0x00, 0x00, 0x00,             /* deauth, mgmt; duration 0 */
        0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, /* Address 1: client */
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, /* Address 2: AP BSSID */
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, /* Address 3: AP BSSID */
        0x00, 0x00,                         /* sequence control */
        0x07, 0x00,                         /* reason code 7, little-endian */
    };
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, tx.frame, sizeof want);
    TEST_ASSERT_EQUAL_STRING("deauth", deauth_kind_str(cfg.kind));
    TEST_ASSERT_EQUAL_UINT32(0u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(1000u, c.remaining_ms);
    TEST_ASSERT_EQUAL_UINT32(1u, c.tx_calls);
    TEST_ASSERT_EQUAL_UINT32(0u, c.tx_errors);
}

static void test_broadcast_disassoc_byte_vector(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DISASSOC, true);
    cfg.reason_code = 8u;
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 100000u));

    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 100000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(DOT11_HDR_LEN + DOT11_BODY_CODE_LEN, tx.len);

    static const uint8_t want[DOT11_HDR_LEN + DOT11_BODY_CODE_LEN] = {
        0xA0, 0x00, 0x00, 0x00,             /* disassoc, mgmt; duration 0 */
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, /* Address 1: broadcast */
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, /* Address 2: AP BSSID */
        0x00, 0x11, 0x22, 0x33, 0x44, 0x55, /* Address 3: AP BSSID */
        0x00, 0x00,                         /* sequence control */
        0x08, 0x00,                         /* reason code 8, little-endian */
    };
    TEST_ASSERT_EQUAL_UINT8_ARRAY(want, tx.frame, sizeof want);
    TEST_ASSERT_EQUAL_STRING("disassoc", deauth_kind_str(cfg.kind));
}

static void test_channel_broadcast_uses_broadcast_addresses(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, true);
    cfg.reason_code = 3u;
    memset(cfg.bssid.a, 0xFFu, sizeof cfg.bssid.a);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 0u));

    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 0u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(DOT11_HDR_LEN + DOT11_BODY_CODE_LEN, tx.len);
    TEST_ASSERT_EQUAL_UINT8(0xC0u, tx.frame[DOT11_OFF_FC]);
    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        TEST_ASSERT_EQUAL_UINT8(DOT11_BROADCAST, tx.frame[DOT11_OFF_ADDR1 + i]);
        TEST_ASSERT_EQUAL_UINT8(DOT11_BROADCAST, tx.frame[DOT11_OFF_ADDR2 + i]);
        TEST_ASSERT_EQUAL_UINT8(DOT11_BROADCAST, tx.frame[DOT11_OFF_ADDR3 + i]);
    }
    TEST_ASSERT_EQUAL_UINT8(3u, tx.frame[DOT11_OFF_BODY]);
}

static void test_interval_rate_and_counters(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, false);
    cfg.interval_ms = 100u;
    cfg.duration_ms = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 0u));

    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);
    /* Tick at start: one frame goes out. */
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 0u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(1u, c.frames_sent);
    /* Inside the interval: no frame, elapsed advances. */
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 50000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(1u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(1u, tx.calls);
    TEST_ASSERT_EQUAL_UINT32(50u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(950u, c.remaining_ms);
    /* Due again at 100 ms. */
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 100000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(2u, c.frames_sent);
    /* A late tick sends at most one frame and rate-limits the next one. */
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 350000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(3u, c.frames_sent);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 400000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(3u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(400u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(600u, c.remaining_ms);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 450000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(4u, c.frames_sent);
}

static void test_duration_end_is_done(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, false);
    cfg.interval_ms = 100u;
    cfg.duration_ms = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 0u));

    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 0u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 500000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(2u, c.frames_sent);

    /* Exactly at the duration: stop done, no frame at/after the deadline. */
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 1000000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(DEAUTH_STOP_DONE, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("done", deauth_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(1000u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, c.remaining_ms);
    TEST_ASSERT_EQUAL_UINT32(2u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(2u, tx.calls);

    /* Further ticks do nothing. */
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_tick(&c, 1100000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(2u, tx.calls);
}

static void test_stalled_deadline_is_timeout(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, false);
    cfg.interval_ms = 100u;
    cfg.duration_ms = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 0u));

    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 0u, tx_cb, &tx));
    /* Within the grace window: normal done. */
    deauth_ctrl_t c2 = c;
    tx_rec_t tx2;
    memset(&tx2, 0, sizeof tx2);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c2, 1000000u + 999999u, tx_cb, &tx2));
    TEST_ASSERT_EQUAL(DEAUTH_STOP_DONE, c2.stop_reason);
    /* Past the grace window: the caller stalled, reported as timeout. */
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 1000000u + 1000001u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(DEAUTH_STOP_TIMEOUT, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("timeout", deauth_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(1000u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, c.remaining_ms);
}

static void test_tx_error_stops_with_error(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, false);
    cfg.interval_ms = 100u;
    cfg.duration_ms = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 0u));

    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);
    tx.fail_on = AKN_ERR_IO;
    tx.fail_at_call = 2u;
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 0u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(1u, c.frames_sent);
    TEST_ASSERT_EQUAL(AKN_ERR_IO, deauth_ctrl_tick(&c, 100000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(DEAUTH_STOP_ERROR, c.stop_reason);
    TEST_ASSERT_EQUAL_STRING("error", deauth_stop_reason_str(c.stop_reason));
    TEST_ASSERT_EQUAL_UINT32(1u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(2u, c.tx_calls);
    TEST_ASSERT_EQUAL_UINT32(1u, c.tx_errors);
    TEST_ASSERT_EQUAL_UINT32(100u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(900u, c.remaining_ms);
    /* Nothing further is transmitted. */
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, deauth_ctrl_tick(&c, 200000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL_UINT32(2u, tx.calls);
}

static void test_bad_arguments_and_clock(void)
{
    deauth_ctrl_t c;
    deauth_ctrl_init(&c);
    deauth_cfg_t cfg = make_cfg(DEAUTH_KIND_DEAUTH, false);
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 500000u));

    tx_rec_t tx;
    memset(&tx, 0, sizeof tx);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_tick(NULL, 500000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_tick(&c, 500000u, NULL, &tx));
    /* A clock that moves backwards is rejected without changing state. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, deauth_ctrl_tick(&c, 499999u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_RUNNING, c.state);
    TEST_ASSERT_EQUAL(0u, tx.calls);

    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_tick(&c, 500000u, tx_cb, &tx));
    TEST_ASSERT_EQUAL(1u, tx.calls);
    deauth_ctrl_reset(&c);
    TEST_ASSERT_EQUAL(DEAUTH_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_UINT32(0u, c.frames_sent);
    TEST_ASSERT_EQUAL(DEAUTH_STOP_NONE, c.stop_reason);

    /* A stop timestamp before start clamps elapsed to zero. */
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, deauth_ctrl_start(&c, 1000000u));
    TEST_ASSERT_TRUE(deauth_ctrl_stop_user(&c, 900000u));
    TEST_ASSERT_EQUAL_UINT32(0u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(1000u, c.remaining_ms);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_confirm_validates_configuration);
    RUN_TEST(test_state_machine_and_stop_cancel);
    RUN_TEST(test_targeted_deauth_byte_vector);
    RUN_TEST(test_broadcast_disassoc_byte_vector);
    RUN_TEST(test_channel_broadcast_uses_broadcast_addresses);
    RUN_TEST(test_interval_rate_and_counters);
    RUN_TEST(test_duration_end_is_done);
    RUN_TEST(test_stalled_deadline_is_timeout);
    RUN_TEST(test_tx_error_stops_with_error);
    RUN_TEST(test_bad_arguments_and_clock);
    return UNITY_END();
}
