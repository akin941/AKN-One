/*
 * test_portal_ctrl.c — pure evil-twin / captive-portal controller state
 * machine and configuration validation (portal_ctrl.h, TASKS.md AKN-0008,
 * ADR-0059). Pure core, host-only.
 */
#include <stdio.h>
#include <string.h>

#include "portal_ctrl.h"
#include "unity.h"

static portal_cfg_t open_cfg(void)
{
    portal_cfg_t cfg;
    memset(&cfg, 0, sizeof cfg);
    memcpy(cfg.ssid, "AKN-Test", 8u);
    cfg.ssid_len = 8u;
    cfg.channel = 6u;
    cfg.security = PORTAL_SEC_OPEN;
    cfg.template_id = PORTAL_TEMPLATE_WIFI_LOGIN;
    return cfg;
}

static void test_cfg_validation(void)
{
    portal_cfg_t cfg = open_cfg();
    TEST_ASSERT_EQUAL(AKN_OK, portal_cfg_validate(&cfg));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(NULL));

    /* Open ignores the password field entirely. */
    memset(cfg.password, 0x7F, sizeof cfg.password);
    TEST_ASSERT_EQUAL(AKN_OK, portal_cfg_validate(&cfg));

    cfg = open_cfg();
    cfg.ssid_len = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    cfg.ssid_len = PORTAL_AP_SSID_MAX + 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    cfg = open_cfg();
    cfg.ssid_len = PORTAL_AP_SSID_MAX;
    TEST_ASSERT_EQUAL(AKN_OK, portal_cfg_validate(&cfg));

    cfg = open_cfg();
    cfg.channel = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    cfg.channel = 15u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    cfg.channel = 14u;
    TEST_ASSERT_EQUAL(AKN_OK, portal_cfg_validate(&cfg));

    cfg = open_cfg();
    cfg.template_id = PORTAL_TEMPLATE_COUNT;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    cfg.template_id = PORTAL_TEMPLATE_ROUTER_UPDATE;
    TEST_ASSERT_EQUAL(AKN_OK, portal_cfg_validate(&cfg));

    cfg = open_cfg();
    cfg.security = PORTAL_SEC_WPA2_PSK;
    (void)snprintf(cfg.password, sizeof cfg.password, "%s", "short7!");
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    (void)snprintf(cfg.password, sizeof cfg.password, "%s", "eight8!!");
    TEST_ASSERT_EQUAL(AKN_OK, portal_cfg_validate(&cfg));
    memset(cfg.password, 'p', 63u);
    cfg.password[63] = '\0';
    TEST_ASSERT_EQUAL(AKN_OK, portal_cfg_validate(&cfg));
    memset(cfg.password, 'p', 64u); /* no NUL terminator inside the array */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    (void)snprintf(cfg.password, sizeof cfg.password, "%s", "bad\x1fpass");
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    (void)snprintf(cfg.password, sizeof cfg.password, "%s", "12345678");
    cfg.password[0] = (char)0x80;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
    cfg.security = (portal_security_t)7;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_cfg_validate(&cfg));
}

static void test_state_machine_and_counters(void)
{
    portal_ctrl_t c;
    portal_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_IDLE, c.state);
    TEST_ASSERT_FALSE(c.configured);

    portal_cfg_t cfg = open_cfg();
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, portal_ctrl_start(&c, 1000u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_confirm(&c, NULL));
    portal_cfg_t bad = cfg;
    bad.channel = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_confirm(&c, &bad));
    TEST_ASSERT_FALSE(c.configured);

    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_TRUE(c.configured);
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_UINT32(0u, c.captures);
    TEST_ASSERT_FALSE(portal_ctrl_add_capture(&c)); /* not AP_UP */

    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_start(&c, 1000000u));
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_AP_STARTING, c.state);
    TEST_ASSERT_FALSE(portal_ctrl_add_capture(&c));
    /* Config is locked while starting/up. */
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, portal_ctrl_confirm(&c, &cfg));
    /* ap_up before started is invalid, and wrong timestamps do not move state. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_ap_up(&c, 999999u));
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_AP_STARTING, c.state);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_ap_up(NULL, 1000000u));

    /* External clock: 1.5 s after start at ap_up, 2.0 s at update. */
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_ap_up(&c, 2500000u));
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_AP_UP, c.state);
    TEST_ASSERT_EQUAL_UINT32(1500u, c.elapsed_ms);
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_update(&c, 3000000u, 3u));
    TEST_ASSERT_EQUAL_UINT32(2000u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT16(3u, c.client_count);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_update(&c, 999999u, 1u));
    TEST_ASSERT_EQUAL_UINT32(2000u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT16(3u, c.client_count);

    TEST_ASSERT_TRUE(portal_ctrl_add_capture(&c));
    TEST_ASSERT_TRUE(portal_ctrl_add_capture(&c));
    TEST_ASSERT_EQUAL_UINT32(2u, c.captures);
    c.captures = UINT32_MAX - 1u;
    TEST_ASSERT_TRUE(portal_ctrl_add_capture(&c));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, c.captures);
    TEST_ASSERT_FALSE(portal_ctrl_add_capture(&c)); /* saturates */
    c.captures = 2u;

    /* AP up/confirm/update guards while running. */
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, portal_ctrl_ap_up(&c, 3100000u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, portal_ctrl_confirm(&c, &cfg));

    /* User stop updates elapsed/clients and freezes the counters. */
    TEST_ASSERT_TRUE(portal_ctrl_stop_user(&c, 3500000u));
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL_INT(PORTAL_STOP_USER, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(2500u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT16(0u, c.client_count);
    TEST_ASSERT_FALSE(portal_ctrl_add_capture(&c));
    TEST_ASSERT_FALSE(portal_ctrl_stop_user(&c, 3600000u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, portal_ctrl_ap_up(&c, 3600000u));
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_update(&c, 3700000u, 9u));
    TEST_ASSERT_EQUAL_UINT16(0u, c.client_count); /* reported 0 outside AP_UP */
    TEST_ASSERT_EQUAL_UINT32(2500u, c.elapsed_ms);
}

static void test_restart_error_stop_and_elapsed_saturation(void)
{
    portal_ctrl_t c;
    portal_ctrl_init(&c);
    portal_cfg_t cfg = open_cfg();
    cfg.security = PORTAL_SEC_WPA2_PSK;
    (void)snprintf(cfg.password, sizeof cfg.password, "%s", "correct-horse");
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_start(&c, 1000u));
    TEST_ASSERT_TRUE(portal_ctrl_add_capture(&c) == false);

    /* Stop straight from AP_STARTING (error reason). */
    TEST_ASSERT_TRUE(portal_ctrl_stop(&c, 5000u, PORTAL_STOP_ERROR));
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL_INT(PORTAL_STOP_ERROR, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(4u, c.elapsed_ms);

    /* Re-confirm from STOPPED resets counters and reason. */
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_INT(PORTAL_STOP_NONE, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(0u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, c.captures);

    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_start(&c, 1000000u));
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_ap_up(&c, 2000000u));
    TEST_ASSERT_TRUE(portal_ctrl_add_capture(&c));
    /* stop(NONE) is treated as a user stop. */
    TEST_ASSERT_TRUE(portal_ctrl_stop(&c, 2000000u, PORTAL_STOP_NONE));
    TEST_ASSERT_EQUAL_INT(PORTAL_STOP_USER, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(1u, c.captures);

    /* Elapsed saturates at UINT32_MAX ms instead of wrapping. */
    portal_ctrl_reset(&c);
    TEST_ASSERT_EQUAL_INT(PORTAL_STATE_IDLE, c.state);
    TEST_ASSERT_FALSE(c.configured);
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_ap_up(&c, 1000u));
    uint64_t huge_us = ((uint64_t)UINT32_MAX + 5000u) * 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, portal_ctrl_update(&c, huge_us, 1u));
    TEST_ASSERT_EQUAL_UINT32(UINT32_MAX, c.elapsed_ms);
}

static void test_strings_and_null_guards(void)
{
    TEST_ASSERT_EQUAL_STRING("idle", portal_state_str(PORTAL_STATE_IDLE));
    TEST_ASSERT_EQUAL_STRING("starting", portal_state_str(PORTAL_STATE_AP_STARTING));
    TEST_ASSERT_EQUAL_STRING("up", portal_state_str(PORTAL_STATE_AP_UP));
    TEST_ASSERT_EQUAL_STRING("stopped", portal_state_str(PORTAL_STATE_STOPPED));
    TEST_ASSERT_EQUAL_STRING("none", portal_stop_reason_str(PORTAL_STOP_NONE));
    TEST_ASSERT_EQUAL_STRING("user", portal_stop_reason_str(PORTAL_STOP_USER));
    TEST_ASSERT_EQUAL_STRING("error", portal_stop_reason_str(PORTAL_STOP_ERROR));
    TEST_ASSERT_EQUAL_STRING("open", portal_security_str(PORTAL_SEC_OPEN));
    TEST_ASSERT_EQUAL_STRING("wpa2", portal_security_str(PORTAL_SEC_WPA2_PSK));

    portal_ctrl_init(NULL);
    portal_ctrl_reset(NULL);
    TEST_ASSERT_FALSE(portal_ctrl_add_capture(NULL));
    TEST_ASSERT_FALSE(portal_ctrl_stop_user(NULL, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_start(NULL, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_ap_up(NULL, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_update(NULL, 0u, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, portal_ctrl_confirm(NULL, NULL));
}

void setUp(void) {}
void tearDown(void) {}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_cfg_validation);
    RUN_TEST(test_state_machine_and_counters);
    RUN_TEST(test_restart_error_stop_and_elapsed_saturation);
    RUN_TEST(test_strings_and_null_guards);
    return UNITY_END();
}
