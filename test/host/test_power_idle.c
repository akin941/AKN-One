/*
 * test_power_idle.c — the backlight's idle policy (TASKS.md STARK-1301, ADR-0038): each transition
 * to the millisecond, a key from each state (consumed only from OFF), holds from each state,
 * release restarting the idle time, the setting "Off", a timeout change in each state, the dim
 * level, and the clock's wrap.
 */
#include "power_idle.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

#define MIN 60000u

static power_idle_t s_p;

static void at(uint32_t t0, power_state_t want)
{
    TEST_ASSERT_EQUAL_STRING(power_state_str(want), power_state_str(power_idle_tick(&s_p, t0)));
}

static void test_transitions_to_the_millisecond(void)
{
    power_idle_init(&s_p, 2u, 1000u);
    at(1000u, POWER_ACTIVE);
    at(1000u + MIN - 1u, POWER_ACTIVE);
    at(1000u + MIN, POWER_DIM);
    at(1000u + 2u * MIN - 1u, POWER_DIM);
    at(1000u + 2u * MIN, POWER_OFF);
    at(1000u + 50u * MIN, POWER_OFF);
}

static void test_keys(void)
{
    power_idle_init(&s_p, 2u, 0u);
    TEST_ASSERT_FALSE(power_idle_key(&s_p, 10u)); /* active: delivered */
    at(10u + MIN, POWER_DIM);
    TEST_ASSERT_FALSE(power_idle_key(&s_p, 10u + MIN)); /* dim: delivered, wakes */
    at(10u + MIN, POWER_ACTIVE);
    at(10u + 3u * MIN, POWER_OFF);
    TEST_ASSERT_TRUE(power_idle_key(&s_p, 10u + 3u * MIN)); /* off: consumed, wakes */
    at(10u + 3u * MIN, POWER_ACTIVE);
    TEST_ASSERT_FALSE(power_idle_key(&s_p, 10u + 3u * MIN + 5u)); /* the next one is delivered */
    at(10u + 3u * MIN + 5u + MIN - 1u, POWER_ACTIVE); /* the key restarted the idle time */
}

static void test_holds(void)
{
    static const power_state_t from[] = {POWER_ACTIVE, POWER_DIM, POWER_OFF};
    for (unsigned i = 0u; i < 3u; i++) {
        power_idle_init(&s_p, 2u, 0u);
        uint32_t t = (uint32_t)i * MIN;
        at(t, from[i]);
        power_idle_hold(&s_p, t);
        TEST_ASSERT_EQUAL(POWER_ACTIVE, s_p.state);
        power_idle_hold(&s_p, t); /* counted */
        at(t + 100u * MIN, POWER_ACTIVE);
        power_idle_release(&s_p, t + 100u * MIN);
        at(t + 101u * MIN, POWER_ACTIVE); /* one hold still in */
        power_idle_release(&s_p, t + 200u * MIN);
        at(t + 200u * MIN + MIN - 1u, POWER_ACTIVE); /* the release restarted the idle time */
        at(t + 200u * MIN + MIN, POWER_DIM);
        power_idle_release(&s_p, t); /* an extra release is harmless */
        TEST_ASSERT_EQUAL_UINT32(0u, s_p.holds);
    }
}

static void test_off_setting_never_dims(void)
{
    power_idle_init(&s_p, 0u, 0u);
    at(1000u * MIN, POWER_ACTIVE);
    TEST_ASSERT_FALSE(power_idle_key(&s_p, 1000u * MIN));
}

static void test_timeout_change_in_each_state(void)
{
    static const power_state_t from[] = {POWER_ACTIVE, POWER_DIM, POWER_OFF};
    for (unsigned i = 0u; i < 3u; i++) {
        power_idle_init(&s_p, 2u, 0u);
        uint32_t t = (uint32_t)i * MIN;
        at(t, from[i]);
        power_idle_set_timeout(&s_p, 10u, t);
        TEST_ASSERT_EQUAL(POWER_ACTIVE, s_p.state);
        at(t + 5u * MIN - 1u, POWER_ACTIVE);
        at(t + 5u * MIN, POWER_DIM);
        at(t + 10u * MIN, POWER_OFF);
    }
}

static void test_levels(void)
{
    power_idle_init(&s_p, 1u, 0u);
    TEST_ASSERT_EQUAL_UINT8(80u, power_idle_level(&s_p, 80u));
    at(MIN / 2u, POWER_DIM);
    TEST_ASSERT_EQUAL_UINT8(20u, power_idle_level(&s_p, 80u));
    TEST_ASSERT_EQUAL_UINT8(10u, power_idle_level(&s_p, 10u)); /* never brighter when dimmed */
    at(MIN, POWER_OFF);
    TEST_ASSERT_EQUAL_UINT8(0u, power_idle_level(&s_p, 80u));
}

static void test_clock_wrap(void)
{
    uint32_t t0 = 0xFFFFFFFFu - 1000u;
    power_idle_init(&s_p, 1u, t0);
    at(t0 + 29999u, POWER_ACTIVE); /* wraps past 0 */
    at(t0 + 30000u, POWER_DIM);
    at(t0 + 60000u, POWER_OFF);
}

/* Runs one press's events through the filter and returns how many were consumed. */
static unsigned press(uint8_t key, const power_key_action_t *ev, unsigned n, uint32_t t)
{
    unsigned eaten = 0u;
    for (unsigned i = 0u; i < n; i++) {
        eaten += power_idle_filter(&s_p, key, ev[i], t + i) ? 1u : 0u;
    }
    return eaten;
}

static void test_filter_swallows_a_whole_press(void)
{
    static const power_key_action_t k_short[] = {POWER_KEY_PRESS, POWER_KEY_RELEASE,
                                                 POWER_KEY_SHORT};
    static const power_key_action_t k_long[] = {POWER_KEY_PRESS,  POWER_KEY_REPEAT,
                                                POWER_KEY_LONG,   POWER_KEY_REPEAT,
                                                POWER_KEY_REPEAT, POWER_KEY_RELEASE};
    /* A short press on a dark screen: PRESS, RELEASE and the SHORT that follows the release
     * (the action a menu takes) are all consumed (STARK-1305's soak found the SHORT leaking). */
    power_idle_init(&s_p, 1u, 0u);
    at(MIN, POWER_OFF);
    TEST_ASSERT_EQUAL_UINT(3u, press(4u, k_short, 3u, MIN));
    TEST_ASSERT_EQUAL_UINT8(POWER_NO_KEY, s_p.swallow);
    TEST_ASSERT_EQUAL_UINT(0u, press(4u, k_short, 3u, MIN + 10u)); /* the next press acts */

    /* A long press, with repeats: everything up to its release. */
    at(3u * MIN, POWER_OFF);
    TEST_ASSERT_EQUAL_UINT(6u, press(0u, k_long, 6u, 3u * MIN));
    TEST_ASSERT_EQUAL_UINT8(POWER_NO_KEY, s_p.swallow);
    TEST_ASSERT_EQUAL_UINT(0u, press(0u, k_short, 3u, 3u * MIN + 10u));

    /* Another key during the swallow is delivered (the screen is lit by then). */
    at(5u * MIN, POWER_OFF);
    TEST_ASSERT_TRUE(power_idle_filter(&s_p, 4u, POWER_KEY_PRESS, 5u * MIN));
    TEST_ASSERT_FALSE(power_idle_filter(&s_p, 1u, POWER_KEY_PRESS, 5u * MIN + 1u));
    TEST_ASSERT_TRUE(power_idle_filter(&s_p, 4u, POWER_KEY_RELEASE, 5u * MIN + 2u));
    TEST_ASSERT_TRUE(power_idle_filter(&s_p, 4u, POWER_KEY_SHORT, 5u * MIN + 3u));
    TEST_ASSERT_FALSE(power_idle_filter(&s_p, 4u, POWER_KEY_PRESS, 5u * MIN + 4u));

    /* A dimmed screen consumes nothing. */
    power_idle_init(&s_p, 1u, 0u);
    at(MIN / 2u, POWER_DIM);
    TEST_ASSERT_EQUAL_UINT(0u, press(4u, k_short, 3u, MIN / 2u));
    TEST_ASSERT_EQUAL(POWER_ACTIVE, s_p.state);
}

static void test_strings(void)
{
    TEST_ASSERT_EQUAL_STRING("active", power_state_str(POWER_ACTIVE));
    TEST_ASSERT_EQUAL_STRING("dim", power_state_str(POWER_DIM));
    TEST_ASSERT_EQUAL_STRING("off", power_state_str(POWER_OFF));
    TEST_ASSERT_EQUAL_STRING("?", power_state_str((power_state_t)7));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_transitions_to_the_millisecond);
    RUN_TEST(test_keys);
    RUN_TEST(test_holds);
    RUN_TEST(test_off_setting_never_dims);
    RUN_TEST(test_timeout_change_in_each_state);
    RUN_TEST(test_levels);
    RUN_TEST(test_clock_wrap);
    RUN_TEST(test_filter_swallows_a_whole_press);
    RUN_TEST(test_strings);
    return UNITY_END();
}
