/*
 * test_trigger_ctrl.c — bounded handshake-trigger wrapper over the AKN-0006
 * deauth controller (TASKS.md AKN-0009, ADR-0060): short-policy bounds,
 * confirmation/start/tick/stop delegation, deauth byte vector, broadcast,
 * stop reasons and TX error handling. Pure; clock passed in, TX callback.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "deauth_ctrl.h"
#include "trigger_ctrl.h"
#include "unity.h"

static const deauth_mac_t k_bssid = {{0x00, 0x11, 0x22, 0x33, 0x44, 0x55}};
static const deauth_mac_t k_client = {{0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB}};

typedef struct {
    unsigned calls;
    akn_err_t fail;
    unsigned fail_at;
    size_t len;
    uint8_t frame[64];
} tx_rec_t;

static akn_err_t tx_cb(void *ctx, const uint8_t *frame, size_t len)
{
    tx_rec_t *r = ctx;
    r->calls++;
    if (r->fail != AKN_OK && r->calls == r->fail_at) {
        return r->fail;
    }
    r->len = len;
    if (len <= sizeof r->frame) {
        memcpy(r->frame, frame, len);
    }
    return AKN_OK;
}

static trigger_cfg_t make_cfg(bool broadcast)
{
    trigger_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    cfg.bssid = k_bssid;
    cfg.client = k_client;
    cfg.broadcast = broadcast;
    cfg.channel = 6u;
    cfg.interval_ms = 250u;
    cfg.duration_ms = 1000u;
    return cfg;
}

void setUp(void)
{}
void tearDown(void)
{}

static void test_cfg_policy_bounds(void)
{
    trigger_cfg_t cfg = make_cfg(false);
    TEST_ASSERT_EQUAL(AKN_OK, trigger_cfg_validate(&cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(NULL));

    cfg = make_cfg(false);
    cfg.interval_ms = TRIGGER_MIN_INTERVAL_MS - 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(&cfg));
    cfg = make_cfg(false);
    cfg.interval_ms = TRIGGER_MAX_INTERVAL_MS + 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(&cfg));
    cfg = make_cfg(false);
    cfg.duration_ms = TRIGGER_MIN_DURATION_MS - 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(&cfg));
    cfg = make_cfg(false);
    cfg.duration_ms = TRIGGER_MAX_DURATION_MS + 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(&cfg));
    /* A 5 s deauth is legal for AKN-0006 but refused as a short trigger. */
    cfg = make_cfg(false);
    cfg.duration_ms = 5000u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(&cfg));

    cfg = make_cfg(false);
    cfg.channel = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(&cfg));
    cfg = make_cfg(false);
    cfg.channel = 15u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(&cfg));
    cfg = make_cfg(false);
    cfg.client = k_bssid; /* client == BSSID refused by the deauth policy */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_cfg_validate(&cfg));
    /* Broadcast with an AP BSSID is allowed. */
    cfg = make_cfg(true);
    TEST_ASSERT_EQUAL(AKN_OK, trigger_cfg_validate(&cfg));
}

static void test_targeted_trigger_byte_vector_and_counters(void)
{
    trigger_ctrl_t c;
    trigger_ctrl_init(&c);
    TEST_ASSERT_EQUAL(DEAUTH_STATE_IDLE, trigger_ctrl_state(&c));
    trigger_cfg_t cfg = make_cfg(false);
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_CONFIRMED, trigger_ctrl_state(&c));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, trigger_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, trigger_ctrl_confirm(&c, NULL));

    tx_rec_t rec;
    memset(&rec, 0, sizeof rec);
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, trigger_ctrl_tick(&c, 0u, tx_cb, &rec));
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_start(&c, 1000000u));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_RUNNING, trigger_ctrl_state(&c));
    uint32_t elapsed0 = trigger_ctrl_elapsed_ms(&c);
    uint32_t remain0 = trigger_ctrl_remaining_ms(&c);
    (void)elapsed0;
    (void)remain0;

    /* Frame at t=0: 26-octet deauth, addr1 client, addr2/3 BSSID, reason 7. */
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_tick(&c, 1000000u, tx_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(1u, rec.calls);
    TEST_ASSERT_EQUAL_size_t(26u, rec.len);
    static const uint8_t k_deauth_head[24] = {
        0xC0, 0x00, 0x00, 0x00, 0x66, 0x77, 0x88, 0x99, 0xAA, 0xBB, 0x00, 0x11, 0x22,
        0x33, 0x44, 0x55, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x00,
    };
    TEST_ASSERT_EQUAL_UINT8_ARRAY(k_deauth_head, rec.frame, sizeof k_deauth_head);
    TEST_ASSERT_EQUAL_UINT8(0x07u, rec.frame[24]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, rec.frame[25]);
    TEST_ASSERT_EQUAL_UINT32(1u, trigger_ctrl_frames_sent(&c));

    /* Rate-limited: same tick repeated sends nothing; next due at +250 ms. */
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_tick(&c, 1100000u, tx_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(1u, rec.calls);
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_tick(&c, 1250000u, tx_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(2u, rec.calls);
    TEST_ASSERT_EQUAL_UINT32(2u, trigger_ctrl_frames_sent(&c));
    TEST_ASSERT_EQUAL_UINT32(250u, trigger_ctrl_elapsed_ms(&c));
    TEST_ASSERT_EQUAL_UINT32(750u, trigger_ctrl_remaining_ms(&c));

    /* Duration end (1000 ms) -> STOPPED/ DONE without another frame. */
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_tick(&c, 2000000u, tx_cb, &rec));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_STOPPED, trigger_ctrl_state(&c));
    TEST_ASSERT_EQUAL(DEAUTH_STOP_DONE, trigger_ctrl_stop_reason(&c));
    TEST_ASSERT_EQUAL_UINT(2u, rec.calls);
    TEST_ASSERT_EQUAL_UINT32(1000u, trigger_ctrl_elapsed_ms(&c));
    TEST_ASSERT_EQUAL_UINT32(0u, trigger_ctrl_remaining_ms(&c));
}

static void test_broadcast_user_stop_and_errors(void)
{
    trigger_ctrl_t c;
    trigger_ctrl_init(&c);
    trigger_cfg_t cfg = make_cfg(true);
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_start(&c, 0u));
    tx_rec_t rec;
    memset(&rec, 0, sizeof rec);
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_tick(&c, 0u, tx_cb, &rec));
    TEST_ASSERT_EQUAL_size_t(26u, rec.len);
    static const uint8_t kBcast[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(kBcast, rec.frame + 4u, 6u); /* Address 1 broadcast */

    /* Immediate user stop. */
    TEST_ASSERT_TRUE(trigger_ctrl_stop_user(&c, 500000u));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_STOPPED, trigger_ctrl_state(&c));
    TEST_ASSERT_EQUAL(DEAUTH_STOP_USER, trigger_ctrl_stop_reason(&c));
    TEST_ASSERT_EQUAL_UINT32(500u, trigger_ctrl_elapsed_ms(&c));
    TEST_ASSERT_FALSE(trigger_ctrl_stop_user(&c, 600000u));

    /* TX failure ends the run with ERROR. */
    trigger_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_start(&c, 0u));
    memset(&rec, 0, sizeof rec);
    rec.fail = AKN_ERR_IO;
    rec.fail_at = 2u;
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_tick(&c, 0u, tx_cb, &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_IO, trigger_ctrl_tick(&c, 250000u, tx_cb, &rec));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_STOPPED, trigger_ctrl_state(&c));
    TEST_ASSERT_EQUAL(DEAUTH_STOP_ERROR, trigger_ctrl_stop_reason(&c));

    /* Cancelling a confirmed config sends nothing. */
    trigger_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_OK, trigger_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_TRUE(trigger_ctrl_stop(&c, 0u, DEAUTH_STOP_USER));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_IDLE, trigger_ctrl_state(&c));
    TEST_ASSERT_EQUAL_UINT32(0u, trigger_ctrl_frames_sent(&c));
    TEST_ASSERT_EQUAL(DEAUTH_STATE_IDLE, trigger_ctrl_state(NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_cfg_policy_bounds);
    RUN_TEST(test_targeted_trigger_byte_vector_and_counters);
    RUN_TEST(test_broadcast_user_stop_and_errors);
    return UNITY_END();
}
