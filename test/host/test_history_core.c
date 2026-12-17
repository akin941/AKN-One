/*
 * test_history_core.c — channel hop schedule and bounded channel/RSSI history
 * (TASKS.md AKN-0004, ADR-0052): deterministic timestamps, window closure,
 * RSSI/frame aggregation, channel wrap, bounded ring overwrite and large clock
 * jumps. Pure; the clock is fed explicitly.
 */
#include <string.h>

#include "history_core.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_hops_and_window_stats(void)
{
    wifi_history_t h;
    wifi_history_init(&h, 1u, 1000u);
    TEST_ASSERT_EQUAL_UINT8(1u, wifi_history_channel(&h));
    TEST_ASSERT_FALSE(wifi_history_advance(&h, 999u));

    wifi_history_on_frame(&h, 100u, -40);
    wifi_history_on_frame(&h, 200u, -50);
    wifi_history_on_frame(&h, 300u, -45);
    TEST_ASSERT_EQUAL_UINT32(3u, h.frames);
    TEST_ASSERT_EQUAL_INT8(-50, h.rssi_min);
    TEST_ASSERT_EQUAL_INT8(-40, h.rssi_max);
    TEST_ASSERT_EQUAL_INT8(-45, h.rssi_last);
    TEST_ASSERT_EQUAL_UINT32(0u, wifi_history_len(&h));

    wifi_history_entry_t cur;
    wifi_history_current(&h, &cur);
    TEST_ASSERT_EQUAL_UINT64(0u, cur.timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(1u, cur.channel);
    TEST_ASSERT_EQUAL_UINT32(3u, cur.frames);

    /* Crossing the dwell closes channel 1's window and opens channel 2's. */
    TEST_ASSERT_FALSE(wifi_history_advance(&h, 999u));
    TEST_ASSERT_TRUE(wifi_history_advance(&h, 1000u));
    TEST_ASSERT_EQUAL_UINT8(2u, wifi_history_channel(&h));
    TEST_ASSERT_EQUAL_UINT32(1u, wifi_history_len(&h));
    const wifi_history_entry_t *e = wifi_history_at(&h, 0u);
    TEST_ASSERT_NOT_NULL(e);
    TEST_ASSERT_EQUAL_UINT64(0u, e->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(1u, e->channel);
    TEST_ASSERT_EQUAL_UINT32(3u, e->frames);
    TEST_ASSERT_EQUAL_INT8(-50, e->rssi_min);
    TEST_ASSERT_EQUAL_INT8(-40, e->rssi_max);
    TEST_ASSERT_EQUAL_INT8(-45, e->rssi_last);

    wifi_history_current(&h, &cur);
    TEST_ASSERT_EQUAL_UINT64(1000u, cur.timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(2u, cur.channel);
    TEST_ASSERT_EQUAL_UINT32(0u, cur.frames);

    /* A frame inside the second window, then the next hop at 2500 closes it. */
    wifi_history_on_frame(&h, 1500u, -60);
    TEST_ASSERT_TRUE(wifi_history_advance(&h, 2500u));
    TEST_ASSERT_EQUAL_UINT8(3u, wifi_history_channel(&h));
    TEST_ASSERT_EQUAL_UINT32(2u, wifi_history_len(&h));
    const wifi_history_entry_t *e2 = wifi_history_at(&h, 1u);
    TEST_ASSERT_NOT_NULL(e2);
    TEST_ASSERT_EQUAL_UINT64(1000u, e2->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(2u, e2->channel);
    TEST_ASSERT_EQUAL_UINT32(1u, e2->frames);
    TEST_ASSERT_EQUAL_INT8(-60, e2->rssi_min);
    TEST_ASSERT_EQUAL_INT8(-60, e2->rssi_max);
    TEST_ASSERT_EQUAL_INT8(-60, e2->rssi_last);
    wifi_history_current(&h, &cur);
    TEST_ASSERT_EQUAL_UINT64(2000u, cur.timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(3u, cur.channel);
    TEST_ASSERT_EQUAL_UINT32(0u, cur.frames);
    TEST_ASSERT_NULL(wifi_history_at(&h, 2u));
}

static void test_single_advance_multiple_windows(void)
{
    wifi_history_t h;
    wifi_history_init(&h, 1u, 1000u);
    TEST_ASSERT_TRUE(wifi_history_advance(&h, 2500u));
    TEST_ASSERT_EQUAL_UINT8(3u, wifi_history_channel(&h));
    TEST_ASSERT_EQUAL_UINT32(2u, wifi_history_len(&h));
    const wifi_history_entry_t *e0 = wifi_history_at(&h, 0u);
    const wifi_history_entry_t *e1 = wifi_history_at(&h, 1u);
    TEST_ASSERT_EQUAL_UINT64(0u, e0->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(1u, e0->channel);
    TEST_ASSERT_EQUAL_UINT32(0u, e0->frames);
    TEST_ASSERT_EQUAL_UINT64(1000u, e1->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(2u, e1->channel);
    wifi_history_entry_t cur;
    wifi_history_current(&h, &cur);
    TEST_ASSERT_EQUAL_UINT64(2000u, cur.timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(3u, cur.channel);
}

static void test_channel_wrap(void)
{
    wifi_history_t h;
    wifi_history_init(&h, 14u, 1000u);
    TEST_ASSERT_TRUE(wifi_history_advance(&h, 1000u));
    TEST_ASSERT_EQUAL_UINT8(1u, wifi_history_channel(&h));
    TEST_ASSERT_EQUAL_UINT8(14u, wifi_history_at(&h, 0u)->channel);

    /* A jump of a multiple of 14 channels closes windows but keeps the channel. */
    wifi_history_init(&h, 1u, 1000u);
    TEST_ASSERT_FALSE(wifi_history_advance(&h, 14u * 1000u));
    TEST_ASSERT_EQUAL_UINT8(1u, wifi_history_channel(&h));
    TEST_ASSERT_EQUAL_UINT32(14u, wifi_history_len(&h));
}

static void test_bounded_ring_math(void)
{
    wifi_history_t h;
    wifi_history_init(&h, 1u, 1000u);
    for (uint32_t i = 0; i < WIFI_HISTORY_RING + 8u; i++) {
        wifi_history_on_frame(&h, (uint64_t)i * 1000u + 100u, (int8_t)(-40 - (int)(i % 5u)));
        TEST_ASSERT_TRUE(wifi_history_advance(&h, (uint64_t)(i + 1u) * 1000u));
    }
    TEST_ASSERT_EQUAL_UINT32(WIFI_HISTORY_RING, wifi_history_len(&h));
    TEST_ASSERT_EQUAL_UINT32(WIFI_HISTORY_RING + 8u, h.count);

    /* 40 windows closed; the oldest surviving is window 8 (timestamp 8000). */
    const wifi_history_entry_t *oldest = wifi_history_at(&h, 0u);
    TEST_ASSERT_EQUAL_UINT64(8000u, oldest->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(9u, oldest->channel);
    TEST_ASSERT_EQUAL_UINT32(1u, oldest->frames);
    TEST_ASSERT_EQUAL_INT8(-43, oldest->rssi_min);
    TEST_ASSERT_EQUAL_INT8(-43, oldest->rssi_last);

    const wifi_history_entry_t *newest = wifi_history_at(&h, WIFI_HISTORY_RING - 1u);
    TEST_ASSERT_EQUAL_UINT64(39000u, newest->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(12u, newest->channel);
    TEST_ASSERT_EQUAL_UINT32(1u, newest->frames);
    TEST_ASSERT_EQUAL_INT8(-44, newest->rssi_min);

    wifi_history_entry_t cur;
    wifi_history_current(&h, &cur);
    TEST_ASSERT_EQUAL_UINT64(40000u, cur.timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(13u, cur.channel);
}

static void test_large_clock_jump_is_bounded(void)
{
    wifi_history_t h;
    wifi_history_init(&h, 1u, 1000u);
    /* 100 elapsed windows: 32 kept (68..99), 100 counted, channel 1 -> 3. */
    TEST_ASSERT_TRUE(wifi_history_advance(&h, 100000u));
    TEST_ASSERT_EQUAL_UINT8(3u, wifi_history_channel(&h));
    TEST_ASSERT_EQUAL_UINT32(WIFI_HISTORY_RING, wifi_history_len(&h));
    TEST_ASSERT_EQUAL_UINT32(100u, h.count);
    const wifi_history_entry_t *oldest = wifi_history_at(&h, 0u);
    const wifi_history_entry_t *newest = wifi_history_at(&h, WIFI_HISTORY_RING - 1u);
    TEST_ASSERT_EQUAL_UINT64(68000u, oldest->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(13u, oldest->channel);
    TEST_ASSERT_EQUAL_UINT32(0u, oldest->frames);
    TEST_ASSERT_EQUAL_UINT64(99000u, newest->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(2u, newest->channel);
    TEST_ASSERT_EQUAL_UINT32(0u, newest->frames);
    wifi_history_entry_t cur;
    wifi_history_current(&h, &cur);
    TEST_ASSERT_EQUAL_UINT64(100000u, cur.timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(3u, cur.channel);
    TEST_ASSERT_EQUAL_UINT32(0u, cur.frames);
}

static void test_args_and_dwell(void)
{
    wifi_history_init(NULL, 1u, 1000u);
    TEST_ASSERT_EQUAL_UINT8(0u, wifi_history_channel(NULL));
    TEST_ASSERT_FALSE(wifi_history_advance(NULL, 10u));
    TEST_ASSERT_EQUAL_UINT32(0u, wifi_history_len(NULL));
    TEST_ASSERT_NULL(wifi_history_at(NULL, 0u));
    wifi_history_on_frame(NULL, 10u, -40);
    wifi_history_current(NULL, NULL);

    wifi_history_t h;
    wifi_history_init(&h, 99u, 0u); /* out-of-range channel -> 1, dwell -> default */
    TEST_ASSERT_EQUAL_UINT8(1u, wifi_history_channel(&h));
    TEST_ASSERT_EQUAL_UINT64(WIFI_HISTORY_DWELL_US, h.dwell_us);
    wifi_history_set_dwell(&h, 500u);
    TEST_ASSERT_EQUAL_UINT64(500u, h.dwell_us);
    wifi_history_set_dwell(&h, 0u); /* ignored */
    TEST_ASSERT_EQUAL_UINT64(500u, h.dwell_us);

    /* Time never moves backwards. */
    TEST_ASSERT_TRUE(wifi_history_advance(&h, 1000u)); /* 2 windows -> ch3, start 1000 */
    TEST_ASSERT_EQUAL_UINT8(3u, wifi_history_channel(&h));
    TEST_ASSERT_FALSE(wifi_history_advance(&h, 999u));
    TEST_ASSERT_EQUAL_UINT8(3u, wifi_history_channel(&h));
    TEST_ASSERT_EQUAL_UINT32(2u, wifi_history_len(&h));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_hops_and_window_stats);
    RUN_TEST(test_single_advance_multiple_windows);
    RUN_TEST(test_channel_wrap);
    RUN_TEST(test_bounded_ring_math);
    RUN_TEST(test_large_clock_jump_is_bounded);
    RUN_TEST(test_args_and_dwell);
    return UNITY_END();
}
