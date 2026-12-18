/*
 * test_ble_conn_flood.c — pure BLE connection-flood controller
 * (TASKS.md AKN-0024, ADR-0073): policy clamps, owned-target validation,
 * attempt cadence and result callbacks, connect-timeout cancel, max-attempt
 * and duration/timeout stops, scan arbiter and start-rate/cool-down limits.
 * Pure core, host-only; no ESP-IDF, no radio, caller-supplied timestamps.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "akn_ble_attack.h"
#include "akn_err.h"
#include "conn_flood_ctrl.h"
#include "unity.h"

typedef struct {
    unsigned attempts;
    unsigned cancels;
    uint8_t addr[6];
    uint8_t addr_type;
    uint32_t timeout_ms;
    akn_err_t ret;
} rec_t;

static akn_err_t attempt_cb(void *ctx, const uint8_t addr[6], uint8_t addr_type,
                            uint32_t timeout_ms)
{
    rec_t *r = ctx;
    if (r->ret != AKN_OK) {
        return r->ret;
    }
    r->attempts++;
    memcpy(r->addr, addr, 6u);
    r->addr_type = addr_type;
    r->timeout_ms = timeout_ms;
    return AKN_OK;
}

static void cancel_cb(void *ctx)
{
    rec_t *r = ctx;
    r->cancels++;
}

static conn_flood_request_t base_req(void)
{
    conn_flood_request_t req;
    memset(&req, 0, sizeof req);
    static const uint8_t addr[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    memcpy(req.addr, addr, sizeof addr);
    req.addr_type = 1u;
    req.interval_ms = 1000u;
    req.timeout_ms = 2000u;
    req.duration_ms = 5000u;
    req.max_attempts = 5u;
    return req;
}

void setUp(void) {}
void tearDown(void) {}

static void test_policy_and_validation(void)
{
    conn_flood_request_t req = base_req();
    conn_flood_effective_t eff;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_policy_apply(NULL, &eff));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_policy_apply(&req, NULL));

    /* Zero fields are invalid requests, not defaults. */
    conn_flood_request_t z;
    z = req;
    z.interval_ms = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_policy_apply(&z, &eff));
    z = req;
    z.timeout_ms = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_policy_apply(&z, &eff));
    z = req;
    z.duration_ms = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_policy_apply(&z, &eff));
    z = req;
    z.max_attempts = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_policy_apply(&z, &eff));

    /* Low requests clamp up; high requests clamp down. */
    z = req;
    z.interval_ms = 10u;
    z.timeout_ms = 10u;
    z.duration_ms = 10u;
    z.max_attempts = 1u;
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_policy_apply(&z, &eff));
    TEST_ASSERT_EQUAL_UINT16(CONN_FLOOD_MIN_INTERVAL_MS, eff.interval_ms);
    TEST_ASSERT_EQUAL_UINT16(CONN_FLOOD_MIN_TIMEOUT_MS, eff.timeout_ms);
    TEST_ASSERT_EQUAL_UINT32(CONN_FLOOD_MIN_DURATION_MS, eff.duration_ms);
    TEST_ASSERT_EQUAL_UINT8(1u, eff.max_attempts);

    z.interval_ms = 9000u;
    z.timeout_ms = 9000u;
    z.duration_ms = 999999u;
    z.max_attempts = 250u;
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_policy_apply(&z, &eff));
    TEST_ASSERT_EQUAL_UINT16(CONN_FLOOD_MAX_INTERVAL_MS, eff.interval_ms);
    TEST_ASSERT_EQUAL_UINT16(CONN_FLOOD_MAX_TIMEOUT_MS, eff.timeout_ms);
    TEST_ASSERT_EQUAL_UINT32(CONN_FLOOD_MAX_DURATION_MS, eff.duration_ms);
    TEST_ASSERT_EQUAL_UINT8(CONN_FLOOD_MAX_ATTEMPTS, eff.max_attempts);

    /* Target validation: non-zero address, addr_type 0..3. */
    conn_flood_ctrl_t c;
    conn_flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_ctrl_confirm(NULL, &req));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_ctrl_confirm(&c, NULL));
    z = req;
    memset(z.addr, 0, sizeof z.addr);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_ctrl_confirm(&c, &z));
    z = req;
    z.addr_type = 4u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_ctrl_confirm(&c, &z));
    z = req;
    z.interval_ms = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_ctrl_confirm(&c, &z));

    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_CONFIRMED, c.state);
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, conn_flood_ctrl_confirm(&c, &req));
    /* Cancelling a CONFIRMED run returns to IDLE without touching the radio. */
    TEST_ASSERT_TRUE(conn_flood_ctrl_stop(&c, 0u, CONN_FLOOD_STOP_NONE));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STOP_NONE, c.stop_reason);

    TEST_ASSERT_EQUAL_STRING("idle", conn_flood_state_str(CONN_FLOOD_STATE_IDLE));
    TEST_ASSERT_EQUAL_STRING("confirmed", conn_flood_state_str(CONN_FLOOD_STATE_CONFIRMED));
    TEST_ASSERT_EQUAL_STRING("running", conn_flood_state_str(CONN_FLOOD_STATE_RUNNING));
    TEST_ASSERT_EQUAL_STRING("stopped", conn_flood_state_str(CONN_FLOOD_STATE_STOPPED));
    TEST_ASSERT_EQUAL_STRING("none", conn_flood_stop_reason_str(CONN_FLOOD_STOP_NONE));
    TEST_ASSERT_EQUAL_STRING("done", conn_flood_stop_reason_str(CONN_FLOOD_STOP_DONE));
    TEST_ASSERT_EQUAL_STRING("user", conn_flood_stop_reason_str(CONN_FLOOD_STOP_USER));
    TEST_ASSERT_EQUAL_STRING("timeout", conn_flood_stop_reason_str(CONN_FLOOD_STOP_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("error", conn_flood_stop_reason_str(CONN_FLOOD_STOP_ERROR));
    TEST_ASSERT_EQUAL_STRING("connected", conn_flood_result_str(CONN_FLOOD_RESULT_CONNECTED));
    TEST_ASSERT_EQUAL_STRING("failed", conn_flood_result_str(CONN_FLOOD_RESULT_FAILED));
    TEST_ASSERT_EQUAL_STRING("timeout", conn_flood_result_str(CONN_FLOOD_RESULT_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("none", conn_flood_result_str(CONN_FLOOD_RESULT_NONE));
}

static void test_cadence_results_and_counters(void)
{
    conn_flood_ctrl_t c;
    conn_flood_ctrl_init(&c);
    conn_flood_request_t req = base_req();
    rec_t rec;
    memset(&rec, 0, sizeof rec);

    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_RUNNING, c.state);
    TEST_ASSERT_EQUAL(BLE_RADIO_CONNECT, conn_flood_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL_UINT8(0u, c.attempts);

    /* First attempt is due immediately with the configured timeout/target. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 0u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(1u, rec.attempts);
    TEST_ASSERT_EQUAL_UINT32(1u, c.attempts);
    TEST_ASSERT_EQUAL_UINT8(1u, rec.addr_type);
    TEST_ASSERT_EQUAL_UINT32(2000u, rec.timeout_ms);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(req.addr, rec.addr, 6u);
    TEST_ASSERT_TRUE(c.attempt_active);

    /* No new attempt before the result, even past the interval. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 500000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(1u, rec.attempts);
    TEST_ASSERT_EQUAL_UINT32(0u, c.connected);
    TEST_ASSERT_EQUAL_UINT32(0u, c.errors);

    /* Connected result: counter + next attempt at result + interval (600+1000 ms). */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_result(&c, 600000u, CONN_FLOOD_RESULT_CONNECTED));
    TEST_ASSERT_EQUAL_UINT32(1u, c.connected);
    TEST_ASSERT_EQUAL_UINT32(0u, c.errors);
    TEST_ASSERT_EQUAL_UINT32(600u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(4400u, c.remaining_ms);
    TEST_ASSERT_FALSE(c.attempt_active);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 1599999u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(1u, rec.attempts);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 1600000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(2u, rec.attempts);
    TEST_ASSERT_EQUAL_UINT32(2u, c.attempts);

    /* Failed and timeout results both count as errors and keep the run going. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_result(&c, 2000000u, CONN_FLOOD_RESULT_FAILED));
    TEST_ASSERT_EQUAL_UINT32(1u, c.errors);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 3000000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(3u, rec.attempts);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_result(&c, 3500000u, CONN_FLOOD_RESULT_TIMEOUT));
    TEST_ASSERT_EQUAL_UINT32(2u, c.errors);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 4500000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(4u, rec.attempts);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_result(&c, 4600000u, CONN_FLOOD_RESULT_CONNECTED));
    TEST_ASSERT_EQUAL_UINT32(2u, c.connected);

    /* Duration ends the run at exactly 5 s. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 5000000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STOP_DONE, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(5000u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, c.remaining_ms);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, conn_flood_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL_UINT32(4u, c.attempts);
    TEST_ASSERT_EQUAL_UINT32(2u, c.connected);
    TEST_ASSERT_EQUAL_UINT32(2u, c.errors);

    /* Wrong-state calls are refused. */
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, conn_flood_ctrl_tick(&c, 5000000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, conn_flood_ctrl_result(&c, 5000000u, CONN_FLOOD_RESULT_FAILED));
}

static void test_attempt_timeout_cancel_and_error(void)
{
    conn_flood_ctrl_t c;
    conn_flood_ctrl_init(&c);
    conn_flood_request_t req = base_req();
    rec_t rec;
    memset(&rec, 0, sizeof rec);

    /* A connect attempt that never resolves is cancelled and counted at its timeout. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 0u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(1u, rec.attempts);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 1999999u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(0u, rec.cancels);
    TEST_ASSERT_EQUAL_UINT32(0u, c.errors);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 2000000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(1u, rec.cancels);
    TEST_ASSERT_FALSE(c.attempt_active);
    TEST_ASSERT_EQUAL_UINT32(1u, c.errors);
    TEST_ASSERT_EQUAL_UINT32(1u, c.attempts);
    /* Next attempt waits one interval after the timeout. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 2999999u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(1u, rec.attempts);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 3000000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT(2u, rec.attempts);

    /* Launch failure stops with ERROR and returns the callback's error. */
    rec.ret = AKN_ERR_IO;
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_result(&c, 3100000u, CONN_FLOOD_RESULT_FAILED));
    TEST_ASSERT_EQUAL(AKN_ERR_IO, conn_flood_ctrl_tick(&c, 4100000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STOP_ERROR, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(3u, c.errors);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, conn_flood_ctrl_radio_mode(&c));

    /* User stop while an attempt is active cancels it immediately. */
    conn_flood_ctrl_init(&c);
    memset(&rec, 0, sizeof rec);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 0u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_TRUE(c.attempt_active);
    TEST_ASSERT_TRUE(conn_flood_ctrl_stop_user(&c, 500000u));
    TEST_ASSERT_EQUAL_UINT(1u, rec.cancels);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STOP_USER, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(500u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(4500u, c.remaining_ms);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, conn_flood_ctrl_radio_mode(&c));
    TEST_ASSERT_FALSE(conn_flood_ctrl_stop_user(&c, 600000u));
}

static void test_max_attempts_duration_and_timeout(void)
{
    conn_flood_ctrl_t c;
    conn_flood_ctrl_init(&c);
    conn_flood_request_t req = base_req();
    req.interval_ms = 500u;
    req.timeout_ms = 1000u;
    req.max_attempts = 2u;
    rec_t rec;
    memset(&rec, 0, sizeof rec);

    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 0u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_result(&c, 100000u, CONN_FLOOD_RESULT_CONNECTED));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_RUNNING, c.state);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 600000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(2u, c.attempts);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_result(&c, 700000u, CONN_FLOOD_RESULT_FAILED));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STOP_DONE, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(2u, c.attempts);
    TEST_ASSERT_EQUAL_UINT32(1u, c.connected);
    TEST_ASSERT_EQUAL_UINT32(1u, c.errors);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, conn_flood_ctrl_radio_mode(&c));

    /* A tick past duration + grace reports timeout. */
    conn_flood_ctrl_init(&c);
    req = base_req();
    req.duration_ms = 1000u;
    req.max_attempts = 60u;
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 2000000u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STOP_DONE, c.stop_reason); /* exactly at grace edge */
    conn_flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 0u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_tick(&c, 2000001u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STOP_TIMEOUT, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT(1u, rec.cancels);

    /* Bad arguments and timestamp before start. */
    conn_flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_ctrl_tick(NULL, 0u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_ctrl_tick(&c, 0u, NULL, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, conn_flood_ctrl_tick(&c, 0u, attempt_cb, cancel_cb, &rec));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 1000000u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, conn_flood_ctrl_tick(&c, 999999u, attempt_cb, cancel_cb, &rec));
}

static void test_scan_arbiter_cooldown_and_rate(void)
{
    conn_flood_ctrl_t c;
    conn_flood_ctrl_init(&c);
    conn_flood_request_t req = base_req();
    req.duration_ms = 60000u;
    req.max_attempts = 60u;
    rec_t rec;
    memset(&rec, 0, sizeof rec);

    /* Scan owns the radio: start refused while CONFIRMED. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_scan_begin(&c));
    TEST_ASSERT_EQUAL(BLE_RADIO_SCAN, conn_flood_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, conn_flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_CONFIRMED, c.state);
    TEST_ASSERT_EQUAL(BLE_RADIO_SCAN, conn_flood_ctrl_radio_mode(&c));
    conn_flood_ctrl_scan_end(&c);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, conn_flood_ctrl_radio_mode(&c));

    /* Run 1 takes the connection side; scan begin is refused meanwhile. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, conn_flood_ctrl_scan_begin(&c));
    TEST_ASSERT_TRUE(conn_flood_ctrl_stop_user(&c, 0u));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_STOPPED, c.state);

    /* Cool-down: restart refused before 1 s, accepted at 1 s. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, conn_flood_ctrl_start(&c, 999999u));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_CONFIRMED, c.state);
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 1000000u));
    TEST_ASSERT_TRUE(conn_flood_ctrl_stop_user(&c, 1000000u));

    /* Use up the 8-start window (2 starts already used). */
    for (uint32_t i = 2u; i < CONN_FLOOD_MAX_STARTS; i++) {
        uint64_t t = (uint64_t)i * 1000000u;
        TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
        TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, t));
        TEST_ASSERT_TRUE(conn_flood_ctrl_stop_user(&c, t));
    }
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, conn_flood_ctrl_start(&c, 8000000u));
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_CONFIRMED, c.state);
    /* Window began at the first start (t = 0): 60 s later a new window opens. */
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 60000000u));
    TEST_ASSERT_TRUE(conn_flood_ctrl_stop_user(&c, 60000000u));

    /* Reset clears state, counters and rate history. */
    conn_flood_ctrl_reset(&c);
    TEST_ASSERT_EQUAL(CONN_FLOOD_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, conn_flood_ctrl_radio_mode(&c));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_confirm(&c, &req));
    TEST_ASSERT_EQUAL(AKN_OK, conn_flood_ctrl_start(&c, 60000000u));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_policy_and_validation);
    RUN_TEST(test_cadence_results_and_counters);
    RUN_TEST(test_attempt_timeout_cancel_and_error);
    RUN_TEST(test_max_attempts_duration_and_timeout);
    RUN_TEST(test_scan_arbiter_cooldown_and_rate);
    return UNITY_END();
}
