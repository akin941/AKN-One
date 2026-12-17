/*
 * test_ble_adv_policy.c — pure BLE advertising policy limits and the
 * single-radio arbiter (TASKS.md AKN-0010 AC 3/AC 4, ADR-0053): clamping
 * into the fixed interval/duration/burst limits, interval-unit conversion,
 * scan-vs-advertising mutual refusal, duration expiry, burst budget,
 * restart cool-down and the per-window start rate limit. Pure core; no
 * ESP-IDF, deterministic timestamps.
 */
#include <stddef.h>
#include <string.h>

#include "akn_ble_attack.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static ble_adv_request_t req(uint16_t interval_ms, uint32_t duration_ms, uint8_t burst)
{
    ble_adv_request_t r = {interval_ms, duration_ms, burst};
    return r;
}

static void test_policy_clamps_into_fixed_limits(void)
{
    ble_adv_effective_t eff;

    /* Typical in-range request passes through (100 ms = 160 units). */
    ble_adv_request_t r = req(100, 5000, 4);
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_policy_apply(&r, &eff));
    TEST_ASSERT_EQUAL_UINT16(100u, eff.interval_ms);
    TEST_ASSERT_EQUAL_UINT16(160u, eff.itvl_units);
    TEST_ASSERT_EQUAL_UINT32(5000u, eff.duration_ms);
    TEST_ASSERT_EQUAL_UINT8(4u, eff.burst);

    /* Below minimum / above maximum clamp instead of being honoured. */
    r = req(50, 999999u, 99);
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_policy_apply(&r, &eff));
    TEST_ASSERT_EQUAL_UINT16(AKN_BLE_ADV_MIN_INTERVAL_MS, eff.interval_ms);
    TEST_ASSERT_EQUAL_UINT16(AKN_BLE_ADV_ITVL_UNITS_MIN, eff.itvl_units);
    TEST_ASSERT_EQUAL_UINT32(AKN_BLE_ADV_MAX_DURATION_MS, eff.duration_ms);
    TEST_ASSERT_EQUAL_UINT8(AKN_BLE_ADV_MAX_BURST, eff.burst);

    r = req(20000, 1000, 1);
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_policy_apply(&r, &eff));
    TEST_ASSERT_EQUAL_UINT16(AKN_BLE_ADV_MAX_INTERVAL_MS, eff.interval_ms);
    TEST_ASSERT_EQUAL_UINT16(AKN_BLE_ADV_ITVL_UNITS_MAX, eff.itvl_units);
}

static void test_policy_interval_units_round_up(void)
{
    ble_adv_effective_t eff;
    ble_adv_request_t r = req(125, 1000, 1); /* 125 ms = 200 units exactly */
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_policy_apply(&r, &eff));
    TEST_ASSERT_EQUAL_UINT16(200u, eff.itvl_units);

    r = req(101, 1000, 1); /* 161.6 units -> 162, never shortened to 161 */
    TEST_ASSERT_EQUAL(AKN_OK, ble_adv_policy_apply(&r, &eff));
    TEST_ASSERT_EQUAL_UINT16(162u, eff.itvl_units);
}

static void test_policy_rejects_null_and_zero(void)
{
    ble_adv_effective_t eff;
    ble_adv_request_t ok = req(200, 1000, 1);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_adv_policy_apply(NULL, &eff));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_adv_policy_apply(&ok, NULL));
    ble_adv_request_t zero_i = req(0, 1000, 1);
    ble_adv_request_t zero_d = req(200, 0, 1);
    ble_adv_request_t zero_b = req(200, 1000, 0);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_adv_policy_apply(&zero_i, &eff));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_adv_policy_apply(&zero_d, &eff));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_adv_policy_apply(&zero_b, &eff));
}

static void test_arbiter_scan_and_adv_are_mutually_exclusive(void)
{
    ble_radio_arbiter_t a;
    ble_radio_arbiter_init(&a);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_radio_mode(&a));
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_radio_mode(NULL));

    ble_adv_effective_t eff;
    ble_adv_request_t r = req(200, 5000, 2);

    /* Scan owns the radio; advertising is refused, scan is idempotent. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_scan_begin(&a));
    TEST_ASSERT_EQUAL(BLE_RADIO_SCAN, ble_radio_mode(&a));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_scan_begin(&a));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_adv_begin(&a, &r, 0u, &eff));
    TEST_ASSERT_EQUAL(BLE_RADIO_SCAN, ble_radio_mode(&a));

    /* Scan ends; advertising starts and blocks the scan in turn. */
    ble_radio_scan_end(&a);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_radio_mode(&a));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, 0u, &eff));
    TEST_ASSERT_EQUAL(BLE_RADIO_ADV, ble_radio_mode(&a));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_scan_begin(&a));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_adv_begin(&a, &r, 0u, &eff));

    /* A scan_end while advertising must not release advertising's ownership. */
    ble_radio_scan_end(&a);
    TEST_ASSERT_EQUAL(BLE_RADIO_ADV, ble_radio_mode(&a));

    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, 1000u));
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_radio_mode(&a));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, ble_radio_adv_stop(&a, 2000u));
}

static void test_arbiter_connect_blocks_scan_and_advertising(void)
{
    ble_radio_arbiter_t a;
    ble_radio_arbiter_init(&a);
    ble_adv_effective_t eff;
    ble_adv_request_t r = req(200, 5000, 2);

    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_radio_connect_begin(NULL));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_connect_begin(&a));
    TEST_ASSERT_EQUAL(BLE_RADIO_CONNECT, ble_radio_mode(&a));
    /* One radio: scan and advertising are refused while connected. */
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_scan_begin(&a));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_adv_begin(&a, &r, 0u, &eff));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_connect_begin(&a));
    /* scan_end/adv_stop never release the connection's ownership. */
    ble_radio_scan_end(&a);
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, ble_radio_adv_stop(&a, 0u));
    TEST_ASSERT_EQUAL(BLE_RADIO_CONNECT, ble_radio_mode(&a));
    ble_radio_connect_end(&a);
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_radio_mode(&a));
    ble_radio_connect_end(&a); /* idempotent */

    /* Connection is refused while scanning or advertising owns the radio. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_scan_begin(&a));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_connect_begin(&a));
    ble_radio_scan_end(&a);
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, 0u, &eff));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_connect_begin(&a));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, 100u));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_connect_begin(&a));
    ble_radio_connect_end(&a);
}

static void test_arbiter_uses_policy_clamped_duration_and_expires(void)
{
    ble_radio_arbiter_t a;
    ble_radio_arbiter_init(&a);
    ble_adv_effective_t eff;
    ble_adv_request_t r = req(100, 999999u, 1);

    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, 5000u, &eff));
    TEST_ASSERT_EQUAL_UINT32(AKN_BLE_ADV_MAX_DURATION_MS, eff.duration_ms);
    TEST_ASSERT_FALSE(ble_radio_adv_expired(&a, 5000u));
    TEST_ASSERT_FALSE(ble_radio_adv_expired(&a, 5000u + AKN_BLE_ADV_MAX_DURATION_MS - 1u));
    TEST_ASSERT_TRUE(ble_radio_adv_expired(&a, 5000u + AKN_BLE_ADV_MAX_DURATION_MS));
    TEST_ASSERT_FALSE(ble_radio_adv_expired(NULL, 0u));

    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, 5000u + 1000u));
    TEST_ASSERT_FALSE(ble_radio_adv_expired(&a, 999999u));

    /* Invalid request is refused without entering ADVERTISING. */
    ble_adv_request_t bad = req(200, 0, 1);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_radio_adv_begin(&a, &bad, 40000u, &eff));
    TEST_ASSERT_EQUAL(BLE_RADIO_IDLE, ble_radio_mode(&a));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_radio_adv_begin(&a, &r, 0u, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, ble_radio_adv_begin(NULL, &r, 0u, &eff));
}

static void test_arbiter_burst_budget(void)
{
    ble_radio_arbiter_t a;
    ble_radio_arbiter_init(&a);
    ble_adv_effective_t eff;
    ble_adv_request_t r = req(200, 5000, 2);

    TEST_ASSERT_EQUAL(AKN_ERR_STATE, ble_radio_adv_renew_payload(&a));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, 0u, &eff));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_renew_payload(&a)); /* second configuration */
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_adv_renew_payload(&a));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, 100u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, ble_radio_adv_renew_payload(&a));
}

static void test_arbiter_restart_cool_down_and_rate_window(void)
{
    ble_radio_arbiter_t a;
    ble_radio_arbiter_init(&a);
    ble_adv_effective_t eff;
    ble_adv_request_t r = req(200, 1000, 1);

    /* First run starts at t=0 and stops at t=0. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, 0u, &eff));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, 0u));
    /* Cool-down: refused 999 ms later, accepted at 1000 ms. */
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_adv_begin(&a, &r, 999u, &eff));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, 1000u, &eff));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, 1000u));

    /* Exhaust the per-window start budget (8 starts including the first two). */
    for (uint32_t i = 2u; i < AKN_BLE_ADV_MAX_STARTS; i++) {
        uint32_t t = i * 1000u;
        TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, t, &eff));
        TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, t));
    }
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_adv_begin(&a, &r, 8000u, &eff));
    /* A new window (>= 60000 ms after the first start) allows another start. */
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, AKN_BLE_ADV_START_WINDOW_MS, &eff));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, AKN_BLE_ADV_START_WINDOW_MS));

    /* Cool-down arithmetic wraps at the 32-bit boundary. */
    ble_radio_arbiter_init(&a);
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_begin(&a, &r, 0xFFFFFF00u, &eff));
    TEST_ASSERT_EQUAL(AKN_OK, ble_radio_adv_stop(&a, 0xFFFFFF00u));
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, ble_radio_adv_begin(&a, &r, 0x00000000u, &eff));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_policy_clamps_into_fixed_limits);
    RUN_TEST(test_policy_interval_units_round_up);
    RUN_TEST(test_policy_rejects_null_and_zero);
    RUN_TEST(test_arbiter_scan_and_adv_are_mutually_exclusive);
    RUN_TEST(test_arbiter_connect_blocks_scan_and_advertising);
    RUN_TEST(test_arbiter_uses_policy_clamped_duration_and_expires);
    RUN_TEST(test_arbiter_burst_budget);
    RUN_TEST(test_arbiter_restart_cool_down_and_rate_window);
    return UNITY_END();
}
