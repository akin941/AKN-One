/*
 * test_wps_pin.c — pure WPS PIN checksum, split-PIN candidate space and
 * lockout/backoff scanner (wps_pin.h, TASKS.md AKN-0027, ADR-0075).
 * Host-only: deterministic candidates, checksum vectors, backoff timing,
 * lockout, AP lockout, stop/resume/restart and bad-input paths.
 */
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "akn_err.h"
#include "unity.h"
#include "wps_pin.h"

#define LOG_MAX 32u

typedef struct {
    unsigned calls;
    char pins[LOG_MAX][WPS_PIN_LEN + 1u];
    wps_scan_phase_t phases[LOG_MAX];
    uint32_t indexes[LOG_MAX];
    int mode;               /* 0 fail, 1 found, 2 half+found, 3 error */
    uint32_t found_at;
    uint32_t half_at;
    uint32_t second_found_at;
} mock_t;

static wps_send_result_t mock_send(void *ctx, const char *pin, wps_scan_phase_t phase,
                                   uint32_t index)
{
    mock_t *m = ctx;
    if (m->calls < LOG_MAX) {
        memcpy(m->pins[m->calls], pin, WPS_PIN_LEN + 1u);
        m->phases[m->calls] = phase;
        m->indexes[m->calls] = index;
    }
    m->calls++;
    switch (m->mode) {
        case 0:
            return WPS_SEND_FAILED;
        case 1:
            return index == m->found_at ? WPS_SEND_FOUND : WPS_SEND_FAILED;
        case 2:
            if (phase == WPS_SCAN_PHASE_FIRST) {
                return index == m->half_at ? WPS_SEND_HALF_FOUND : WPS_SEND_FAILED;
            }
            return index == m->second_found_at ? WPS_SEND_FOUND : WPS_SEND_FAILED;
        case 3:
            return WPS_SEND_ERROR;
        case 4:
            return WPS_SEND_HALF_FOUND;
        default:
            return WPS_SEND_ERROR;
    }
}

static wps_scan_cfg_t fast_cfg(uint8_t max_failures, uint8_t max_lockouts,
                               uint32_t backoff_ms)
{
    wps_scan_cfg_t cfg;
    cfg.max_failures = max_failures;
    cfg.max_lockouts = max_lockouts;
    cfg.backoff_base_ms = backoff_ms;
    return cfg;
}

void setUp(void) {}
void tearDown(void) {}

static void test_checksum_vectors(void)
{
    const uint8_t d1234567[7] = {1u, 2u, 3u, 4u, 5u, 6u, 7u};
    uint8_t check = 0xFFu;
    TEST_ASSERT_EQUAL(AKN_OK, akn_wps_pin_checksum(d1234567, &check));
    TEST_ASSERT_EQUAL_UINT8(0u, check);

    bool trivial = true;
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_validate("12345670", 8u, &trivial));
    TEST_ASSERT_FALSE(trivial);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_validate("12345671", 8u, &trivial));
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_validate("12345670", 8u, NULL));

    /* 00000000 passes the checksum but is flagged trivial for caller policy. */
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_validate("00000000", 8u, &trivial));
    TEST_ASSERT_TRUE(trivial);
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_validate("55555555", 8u, &trivial));
    TEST_ASSERT_TRUE(trivial);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_validate("11111111", 8u, &trivial));

    /* Bounds, non-digits, NUL, wrong length. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_validate(NULL, 8u, &trivial));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_validate("1234567", 7u, &trivial));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_validate("123456700", 9u, &trivial));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_validate("1234567a", 8u, &trivial));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_validate(" 1234567", 8u, &trivial));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_validate("1234\0" "670", 8u, &trivial));

    uint8_t bad_digit[7] = {1u, 2u, 3u, 4u, 5u, 6u, 10u};
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_wps_pin_checksum(bad_digit, &check));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_wps_pin_checksum(NULL, &check));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, akn_wps_pin_checksum(d1234567, NULL));

    char pin[WPS_PIN_LEN + 1u];
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_from_digits(d1234567, pin));
    TEST_ASSERT_EQUAL_STRING("12345670", pin);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_from_digits(NULL, pin));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_from_digits(d1234567, NULL));
}

static void test_candidate_space(void)
{
    static const char *k_first10[10] = {
        "00000000", "00010009", "00020008", "00030007", "00040006",
        "00050005", "00060004", "00070003", "00080002", "00090001",
    };
    char pin[WPS_PIN_LEN + 1u];
    for (uint32_t i = 0u; i < 10u; i++) {
        TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_first(i, pin));
        TEST_ASSERT_EQUAL_STRING(k_first10[i], pin);
        bool trivial = false;
        TEST_ASSERT_EQUAL(AKN_OK, wps_pin_validate(pin, WPS_PIN_LEN, &trivial));
    }
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_first(9999u, pin));
    TEST_ASSERT_EQUAL_STRING("99990008", pin);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_candidate_first(10000u, pin));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_candidate_first(0u, NULL));

    /* Every first-half candidate is checksum-valid with digits 5..7 zero. */
    for (uint32_t i = 0u; i < WPS_SCAN_FIRST_CANDIDATES; i++) {
        TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_first(i, pin));
        TEST_ASSERT_EQUAL(AKN_OK, wps_pin_validate(pin, WPS_PIN_LEN, NULL));
        TEST_ASSERT_EQUAL_INT('0', pin[4]);
        TEST_ASSERT_EQUAL_INT('0', pin[5]);
        TEST_ASSERT_EQUAL_INT('0', pin[6]);
    }

    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_second(1234u, 0u, pin));
    TEST_ASSERT_EQUAL_STRING("12340002", pin);
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_second(1234u, 1u, pin));
    TEST_ASSERT_EQUAL_STRING("12340019", pin);
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_second(1234u, 999u, pin));
    TEST_ASSERT_EQUAL_STRING("12349999", pin);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_candidate_second(1234u, 1000u, pin));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_candidate_second(10000u, 0u, pin));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_pin_candidate_second(1234u, 0u, NULL));

    /* Every second-half candidate is checksum-valid and keeps the first half. */
    for (uint32_t i = 0u; i < WPS_SCAN_SECOND_CANDIDATES; i++) {
        TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_second(1234u, i, pin));
        TEST_ASSERT_EQUAL(AKN_OK, wps_pin_validate(pin, WPS_PIN_LEN, NULL));
        TEST_ASSERT_EQUAL_INT('1', pin[0]);
        TEST_ASSERT_EQUAL_INT('2', pin[1]);
        TEST_ASSERT_EQUAL_INT('3', pin[2]);
        TEST_ASSERT_EQUAL_INT('4', pin[3]);
    }
}

static void test_scan_sequence_and_found(void)
{
    wps_scan_t s;
    wps_scan_cfg_default(NULL);
    wps_scan_cfg_t defaults;
    wps_scan_cfg_default(&defaults);
    TEST_ASSERT_EQUAL_UINT8(3u, defaults.max_failures);
    TEST_ASSERT_EQUAL_UINT8(3u, defaults.max_lockouts);
    TEST_ASSERT_EQUAL_UINT32(30000u, defaults.backoff_base_ms);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_cfg_validate(&defaults));

    wps_scan_init(&s);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_IDLE, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_NONE, s.stop_reason);

    wps_scan_cfg_t cfg = fast_cfg(10u, 10u, 1000u);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 1000000u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_FIRST, s.phase);
    TEST_ASSERT_EQUAL_UINT64(1000000u, s.started_us);

    mock_t m;
    memset(&m, 0, sizeof m);
    static const char *k_first10[10] = {
        "00000000", "00010009", "00020008", "00030007", "00040006",
        "00050005", "00060004", "00070003", "00080002", "00090001",
    };
    uint64_t now = 1000000u;
    for (uint32_t i = 0u; i < 10u; i++) {
        now += 1000u;
        TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
        TEST_ASSERT_EQUAL_STRING(k_first10[i], m.pins[i]);
        TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_FIRST, m.phases[i]);
        TEST_ASSERT_EQUAL_UINT32(i, m.indexes[i]);
    }
    TEST_ASSERT_EQUAL_UINT(10u, m.calls);
    TEST_ASSERT_EQUAL_UINT32(10u, s.attempted);
    TEST_ASSERT_EQUAL_UINT32(10u, s.sent);
    TEST_ASSERT_EQUAL_UINT64(10u, wps_scan_elapsed_ms(&s));
    /* The 10th consecutive failure hits max_failures -> BACKOFF. */
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL_UINT32(1u, s.backoff_count);
    TEST_ASSERT_EQUAL_UINT8(1u, s.lockout_count);

    /* Full PIN found at FIRST index 2. */
    wps_scan_init(&s);
    memset(&m, 0, sizeof m);
    m.mode = 1;
    m.found_at = 2u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 100u, mock_send, &m));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 200u, mock_send, &m));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 300u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_DONE, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_FOUND, s.stop_reason);
    TEST_ASSERT_TRUE(s.have_found_pin);
    TEST_ASSERT_EQUAL_STRING("00020008", s.found_pin);
    TEST_ASSERT_EQUAL_UINT32(3u, s.attempted);
    TEST_ASSERT_EQUAL_UINT32(3u, s.sent);
    TEST_ASSERT_EQUAL_UINT64(0u, wps_scan_elapsed_ms(&s));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_tick(&s, 400u, mock_send, &m));
}

static void test_scan_half_transition_and_exhaustion(void)
{
    wps_scan_t s;
    mock_t m;
    wps_scan_cfg_t cfg = fast_cfg(10u, 10u, 1000u);
    wps_scan_init(&s);
    memset(&m, 0, sizeof m);
    m.mode = 2;
    m.half_at = WPS_SCAN_FIRST_CANDIDATES - 1u; /* 9999 */
    m.second_found_at = 1u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 0u));
    /* Jump close to the end of the first half to keep the test bounded. */
    s.index = WPS_SCAN_FIRST_CANDIDATES - 2u; /* 9998 */

    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 1000u, mock_send, &m)); /* 9998 fail */
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    TEST_ASSERT_EQUAL_UINT32(9999u, s.index);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 2000u, mock_send, &m)); /* 9999 half */
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_SECOND, s.phase);
    TEST_ASSERT_EQUAL_UINT32(9999u, s.first_half);
    TEST_ASSERT_EQUAL_UINT32(0u, s.index);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 3000u, mock_send, &m)); /* second 0 fail */
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 4000u, mock_send, &m)); /* second 1 found */
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_DONE, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_FOUND, s.stop_reason);
    char expect[WPS_PIN_LEN + 1u];
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_second(9999u, 1u, expect));
    TEST_ASSERT_EQUAL_STRING(expect, s.found_pin);
    TEST_ASSERT_EQUAL_UINT(4u, m.calls);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_FIRST, m.phases[0]);
    TEST_ASSERT_EQUAL_UINT32(9998u, m.indexes[0]);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_FIRST, m.phases[1]);
    TEST_ASSERT_EQUAL_UINT32(9999u, m.indexes[1]);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_SECOND, m.phases[2]);
    TEST_ASSERT_EQUAL_UINT32(0u, m.indexes[2]);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_SECOND, m.phases[3]);
    TEST_ASSERT_EQUAL_UINT32(1u, m.indexes[3]);

    /* Second half exhaustion -> DONE/exhausted. */
    wps_scan_init(&s);
    memset(&m, 0, sizeof m);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 0u));
    s.phase = WPS_SCAN_PHASE_SECOND;
    s.first_half = 1234u;
    s.index = WPS_SCAN_SECOND_CANDIDATES - 1u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 100u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_DONE, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_EXHAUSTED, s.stop_reason);
    TEST_ASSERT_FALSE(s.have_found_pin);
    TEST_ASSERT_EQUAL_STRING("12349999", m.pins[0]);

    /* First-half exhaustion -> DONE/exhausted (never enters second phase). */
    wps_scan_init(&s);
    memset(&m, 0, sizeof m);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 0u));
    s.index = WPS_SCAN_FIRST_CANDIDATES - 1u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 100u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_DONE, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_EXHAUSTED, s.stop_reason);
    TEST_ASSERT_EQUAL_STRING("99990008", m.pins[0]);

    /* HALF_FOUND in the second phase is a transport/protocol error. */
    wps_scan_init(&s);
    memset(&m, 0, sizeof m);
    m.mode = 4;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 0u));
    s.phase = WPS_SCAN_PHASE_SECOND;
    s.first_half = 1234u;
    TEST_ASSERT_EQUAL(AKN_ERR_IO, wps_scan_tick(&s, 100u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ERROR, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_ERROR, s.stop_reason);
}

static void test_backoff_and_lockout(void)
{
    wps_scan_t s;
    mock_t m;
    memset(&m, 0, sizeof m);
    wps_scan_init(&s);
    /* NULL cfg selects the documented defaults: 3 failures, 3 lockouts, 30 s. */
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, NULL, 0u));
    TEST_ASSERT_EQUAL_UINT8(3u, s.cfg.max_failures);

    uint64_t now = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));           /* 0 */
    now = 1000000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));           /* 1 */
    now = 2000000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));           /* 2 */
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL_UINT32(3u, s.sent);
    TEST_ASSERT_EQUAL_UINT32(1u, s.backoff_count);
    TEST_ASSERT_EQUAL_UINT8(1u, s.lockout_count);
    TEST_ASSERT_EQUAL_UINT64(32000000u, s.backoff_until_us); /* 2 s + 30 s * 1 */
    TEST_ASSERT_EQUAL_UINT64(2000u, wps_scan_elapsed_ms(&s));

    /* No callback while the backoff deadline has not passed. */
    now = 31000000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
    TEST_ASSERT_EQUAL_UINT32(3u, s.sent);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL_UINT64(31000u, wps_scan_elapsed_ms(&s));

    /* At the deadline the scan resumes with the next candidate. */
    now = 32000000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    TEST_ASSERT_EQUAL_UINT32(4u, s.sent);
    TEST_ASSERT_EQUAL_STRING("00030007", m.pins[3]);

    /* Second failure sequence: 2 more failures -> backoff 60 s. */
    now += 1000000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
    now += 1000000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL_UINT32(2u, s.backoff_count);
    TEST_ASSERT_EQUAL_UINT8(2u, s.lockout_count);
    TEST_ASSERT_EQUAL_UINT64(now + 60000000u, s.backoff_until_us);

    /* Third sequence: 90 s backoff. */
    now = s.backoff_until_us;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
    for (int i = 0; i < 2; i++) {
        now += 1000000u;
        TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
    }
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL_UINT32(3u, s.backoff_count);
    TEST_ASSERT_EQUAL_UINT8(3u, s.lockout_count);
    TEST_ASSERT_EQUAL_UINT64(now + 90000000u, s.backoff_until_us);

    /* Fourth sequence exceeds max_lockouts (3) -> LOCKED. */
    now = s.backoff_until_us;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
    for (int i = 0; i < 2; i++) {
        now += 1000000u;
        TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, now, mock_send, &m));
    }
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_LOCKED, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_LOCKED, s.stop_reason);
    TEST_ASSERT_EQUAL_UINT8(4u, s.lockout_count);
    TEST_ASSERT_EQUAL_UINT32(3u, s.backoff_count);
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_tick(&s, now + 1000000u, mock_send, &m));

    /* Parametric policy: 1 failure, 2 lockouts, 100 ms base. */
    memset(&m, 0, sizeof m);
    wps_scan_init(&s);
    wps_scan_cfg_t cfg = fast_cfg(1u, 2u, 100u);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 500000u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 500000u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL_UINT64(600000u, s.backoff_until_us);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 600000u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL_UINT64(800000u, s.backoff_until_us); /* 100 ms * lockout 2 */
    TEST_ASSERT_EQUAL_UINT8(2u, s.lockout_count);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 800000u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_LOCKED, s.state);
}

static void test_stop_resume_restart(void)
{
    wps_scan_t s;
    mock_t m;
    memset(&m, 0, sizeof m);
    wps_scan_init(&s);
    wps_scan_cfg_t cfg = fast_cfg(3u, 3u, 1000u);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 0u, mock_send, &m));        /* idx 0 */
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 1000000u, mock_send, &m));  /* idx 1 */
    TEST_ASSERT_EQUAL_UINT32(2u, s.index);

    wps_scan_stop(&s, 2000000u);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOPPED, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_USER, s.stop_reason);
    TEST_ASSERT_EQUAL_UINT64(2000u, wps_scan_elapsed_ms(&s));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_tick(&s, 3000000u, mock_send, &m));

    /* Resume continues at index 2 without repeating earlier candidates. */
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_resume(&s, 3000000u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 3000000u, mock_send, &m));
    TEST_ASSERT_EQUAL_STRING("00020008", m.pins[2]);

    /* The consecutive-failure count persists across stop/resume, so the
     * failure at index 2 (third in the sequence) enters 1 s backoff. */
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 3100000u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL_UINT64(4000000u, s.backoff_until_us);
    TEST_ASSERT_EQUAL_UINT64(2100u, wps_scan_elapsed_ms(&s));

    /* Stop during backoff freezes elapsed and keeps the deadline. */
    wps_scan_stop(&s, 3500000u);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOPPED, s.state);
    TEST_ASSERT_EQUAL_UINT64(2500u, wps_scan_elapsed_ms(&s));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_resume(&s, 3600000u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    unsigned before = m.calls;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 3700000u, mock_send, &m));
    TEST_ASSERT_EQUAL_UINT(before, m.calls);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 4000000u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    TEST_ASSERT_EQUAL_UINT(++before, m.calls);

    /* Restart resets progress, counters and lockouts while keeping cfg. */
    s.lockout_count = 2u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_restart(&s, 10000000u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_NONE, s.stop_reason);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_FIRST, s.phase);
    TEST_ASSERT_EQUAL_UINT32(0u, s.index);
    TEST_ASSERT_EQUAL_UINT32(0u, s.attempted);
    TEST_ASSERT_EQUAL_UINT32(0u, s.sent);
    TEST_ASSERT_EQUAL_UINT8(0u, s.lockout_count);
    TEST_ASSERT_EQUAL_UINT32(0u, s.backoff_count);
    TEST_ASSERT_EQUAL_UINT64(0u, wps_scan_elapsed_ms(&s));
    TEST_ASSERT_EQUAL_UINT8(3u, s.cfg.max_failures);
    memset(&m, 0, sizeof m);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 10000000u, mock_send, &m));
    TEST_ASSERT_EQUAL_STRING("00000000", m.pins[0]);

    /* Stop works from every state. */
    wps_scan_init(&s);
    wps_scan_stop(&s, 0u);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOPPED, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_USER, s.stop_reason);

    wps_scan_init(&s);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_ap_lockout(&s, 100u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_LOCKED, s.state);
    wps_scan_stop(&s, 200u);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOPPED, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_USER, s.stop_reason);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_restart(&s, 300u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    TEST_ASSERT_EQUAL_UINT8(3u, s.cfg.max_failures);

    memset(&m, 0, sizeof m);
    m.mode = 3;
    TEST_ASSERT_EQUAL(AKN_ERR_IO, wps_scan_tick(&s, 400u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ERROR, s.state);
    wps_scan_stop(&s, 500u);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOPPED, s.state);

    wps_scan_stop(NULL, 0u);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_resume(NULL, 0u));
}

static void test_ap_lockout_and_bad_input(void)
{
    wps_scan_t s;
    mock_t m;
    memset(&m, 0, sizeof m);
    wps_scan_init(&s);
    wps_scan_cfg_t cfg = fast_cfg(3u, 3u, 1000u);

    /* Invalid configurations. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_cfg_validate(NULL));
    wps_scan_cfg_t bad = cfg;
    bad.max_failures = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_cfg_validate(&bad));
    bad.max_failures = 11u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_cfg_validate(&bad));
    bad = cfg;
    bad.max_lockouts = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_cfg_validate(&bad));
    bad.max_lockouts = 11u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_cfg_validate(&bad));
    bad = cfg;
    bad.backoff_base_ms = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_cfg_validate(&bad));
    bad.backoff_base_ms = WPS_SCAN_BACKOFF_BASE_MAX_MS + 1u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_cfg_validate(&bad));
    bad = cfg;
    bad.max_failures = 1u;
    bad.max_lockouts = 10u;
    bad.backoff_base_ms = WPS_SCAN_BACKOFF_BASE_MAX_MS;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_cfg_validate(&bad));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_start(NULL, &cfg, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &bad, 0u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ITERATE, s.state);
    wps_scan_init(&s);
    bad.backoff_base_ms = 0u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_start(&s, &bad, 0u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_IDLE, s.state);
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_tick(&s, 0u, mock_send, &m));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_ap_lockout(&s, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_resume(&s, 0u));

    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 1000u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_start(&s, &cfg, 1000u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_tick(NULL, 1000u, mock_send, &m));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_tick(&s, 1000u, NULL, &m));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_tick(&s, 999u, mock_send, &m));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_resume(&s, 1000u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_restart(NULL, 0u));

    /* AP lockout signal from ITERATE and from BACKOFF. */
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 1000u, mock_send, &m));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_ap_lockout(&s, 2000u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_LOCKED, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_AP_LOCKED, s.stop_reason);
    TEST_ASSERT_EQUAL_UINT64(1u, wps_scan_elapsed_ms(&s));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_ap_lockout(&s, 3000u));
    TEST_ASSERT_EQUAL(AKN_ERR_STATE, wps_scan_tick(&s, 3000u, mock_send, &m));

    wps_scan_init(&s);
    wps_scan_cfg_t one = fast_cfg(1u, 3u, 1000u);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &one, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&s, 0u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, s.state);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_ap_lockout(&s, 500u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_LOCKED, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_AP_LOCKED, s.stop_reason);

    /* Callback error. */
    wps_scan_init(&s);
    memset(&m, 0, sizeof m);
    m.mode = 3;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_IO, wps_scan_tick(&s, 100u, mock_send, &m));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_ERROR, s.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_ERROR, s.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(1u, s.attempted);
    TEST_ASSERT_EQUAL_UINT32(1u, s.sent);

    /* Resume rejects a backwards timestamp and a NULL scanner. */
    wps_scan_init(&s);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&s, &cfg, 5000u));
    wps_scan_stop(&s, 5000u);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_scan_resume(&s, 4999u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_resume(&s, 5000u));

    /* String tables. */
    TEST_ASSERT_EQUAL_STRING("idle", wps_scan_state_str(WPS_SCAN_IDLE));
    TEST_ASSERT_EQUAL_STRING("iterate", wps_scan_state_str(WPS_SCAN_ITERATE));
    TEST_ASSERT_EQUAL_STRING("backoff", wps_scan_state_str(WPS_SCAN_BACKOFF));
    TEST_ASSERT_EQUAL_STRING("locked", wps_scan_state_str(WPS_SCAN_LOCKED));
    TEST_ASSERT_EQUAL_STRING("done", wps_scan_state_str(WPS_SCAN_DONE));
    TEST_ASSERT_EQUAL_STRING("stopped", wps_scan_state_str(WPS_SCAN_STOPPED));
    TEST_ASSERT_EQUAL_STRING("error", wps_scan_state_str(WPS_SCAN_ERROR));
    TEST_ASSERT_EQUAL_STRING("?", wps_scan_state_str((wps_scan_state_t)99));
    TEST_ASSERT_EQUAL_STRING("none", wps_scan_stop_reason_str(WPS_SCAN_STOP_NONE));
    TEST_ASSERT_EQUAL_STRING("found", wps_scan_stop_reason_str(WPS_SCAN_STOP_FOUND));
    TEST_ASSERT_EQUAL_STRING("exhausted",
                             wps_scan_stop_reason_str(WPS_SCAN_STOP_EXHAUSTED));
    TEST_ASSERT_EQUAL_STRING("user", wps_scan_stop_reason_str(WPS_SCAN_STOP_USER));
    TEST_ASSERT_EQUAL_STRING("locked", wps_scan_stop_reason_str(WPS_SCAN_STOP_LOCKED));
    TEST_ASSERT_EQUAL_STRING("ap_locked",
                             wps_scan_stop_reason_str(WPS_SCAN_STOP_AP_LOCKED));
    TEST_ASSERT_EQUAL_STRING("error", wps_scan_stop_reason_str(WPS_SCAN_STOP_ERROR));
    TEST_ASSERT_EQUAL_STRING("?", wps_scan_stop_reason_str((wps_scan_stop_reason_t)99));
    TEST_ASSERT_EQUAL_UINT64(0u, wps_scan_elapsed_ms(NULL));
}


int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_checksum_vectors);
    RUN_TEST(test_candidate_space);
    RUN_TEST(test_scan_sequence_and_found);
    RUN_TEST(test_scan_half_transition_and_exhaustion);
    RUN_TEST(test_backoff_and_lockout);
    RUN_TEST(test_stop_resume_restart);
    RUN_TEST(test_ap_lockout_and_bad_input);
    return UNITY_END();
}
