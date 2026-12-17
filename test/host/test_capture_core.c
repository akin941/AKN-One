/*
 * test_capture_core.c — full-frame capture records and the bounded frame ring
 * (TASKS.md AKN-0004, ADR-0052): record layout, truncation flag semantics, ring
 * overwrite math, direct oldest-first access and the zero-copy visitor. Pure.
 */
#include <string.h>

#include "capture_core.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static uint8_t s_big[WIFI_CAPTURE_FRAME_MAX + 1u];

static void test_record_layout_and_truncation(void)
{
    wifi_capture_frame_t f;
    memset(&f, 0xA5, sizeof f);
    uint8_t data[200];
    for (size_t i = 0; i < sizeof data; i++) {
        data[i] = (uint8_t)(i * 3u + 1u);
    }

    TEST_ASSERT_EQUAL(AKN_OK,
                      capture_frame_set(&f, data, sizeof data, 300u, -42, 6u, 123456789ULL, true));
    TEST_ASSERT_EQUAL_UINT64(123456789ULL, f.timestamp_us);
    TEST_ASSERT_EQUAL_UINT16(200u, f.len);
    TEST_ASSERT_EQUAL_UINT16(300u, f.wire_len);
    TEST_ASSERT_EQUAL_INT8(-42, f.rssi);
    TEST_ASSERT_EQUAL_UINT8(6u, f.channel);
    TEST_ASSERT_TRUE(f.truncated);
    TEST_ASSERT_EQUAL_MEMORY(data, f.data, sizeof data);

    /* wire_len > len forces the truncation flag even when the caller passed false. */
    TEST_ASSERT_EQUAL(AKN_OK, capture_frame_set(&f, data, 128u, 155u, -50, 11u, 7u, false));
    TEST_ASSERT_EQUAL_UINT16(128u, f.len);
    TEST_ASSERT_EQUAL_UINT16(155u, f.wire_len);
    TEST_ASSERT_TRUE(f.truncated);
    TEST_ASSERT_EQUAL_MEMORY(data, f.data, 128u);

    /* A complete frame at the documented maximum is accepted. */
    memset(s_big, 0x5A, sizeof s_big);
    TEST_ASSERT_EQUAL(AKN_OK, capture_frame_set(&f, s_big, WIFI_CAPTURE_FRAME_MAX,
                                                WIFI_CAPTURE_FRAME_MAX, -30, 1u, 9u, false));
    TEST_ASSERT_EQUAL_UINT16((uint16_t)WIFI_CAPTURE_FRAME_MAX, f.len);
    TEST_ASSERT_FALSE(f.truncated);

    /* Invalid arguments leave the record alone. */
    wifi_capture_frame_t keep = f;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      capture_frame_set(NULL, data, 10u, 10u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      capture_frame_set(&f, NULL, 10u, 10u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      capture_frame_set(&f, data, 0u, 10u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      capture_frame_set(&f, s_big, WIFI_CAPTURE_FRAME_MAX + 1u,
                                        WIFI_CAPTURE_FRAME_MAX + 1u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      capture_frame_set(&f, data, 20u, 19u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL_MEMORY(&keep, &f, sizeof f);
}

static void test_ring_overwrites_oldest(void)
{
    wifi_capture_ring_t r;
    capture_ring_init(&r);
    TEST_ASSERT_EQUAL_UINT32(0u, capture_ring_len(&r));
    TEST_ASSERT_NULL(capture_ring_at(&r, 0u));
    TEST_ASSERT_NULL(capture_ring_newest(&r));

    for (uint32_t i = 0; i < WIFI_CAPTURE_FRAME_RING + 3u; i++) {
        uint8_t bytes[4] = {(uint8_t)i, (uint8_t)(i + 1u), 0xAA, 0xBB};
        TEST_ASSERT_EQUAL(AKN_OK, capture_ring_push_raw(
                                      &r, bytes, sizeof bytes, sizeof bytes, (int8_t)(-40 - (int)i),
                                      (uint8_t)((i % 14u) + 1u), (uint64_t)i * 1000u, false));
    }
    TEST_ASSERT_EQUAL_UINT32(WIFI_CAPTURE_FRAME_RING, capture_ring_len(&r));
    TEST_ASSERT_EQUAL_UINT32(WIFI_CAPTURE_FRAME_RING + 3u, r.count);
    TEST_ASSERT_NULL(capture_ring_at(&r, WIFI_CAPTURE_FRAME_RING));

    /* With RING=8 and 11 pushes, the oldest survivor is i=3, newest i=10. */
    const wifi_capture_frame_t *oldest = capture_ring_at(&r, 0u);
    TEST_ASSERT_NOT_NULL(oldest);
    TEST_ASSERT_EQUAL_UINT64(3000u, oldest->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(3u, oldest->data[0]);
    TEST_ASSERT_EQUAL_UINT16(4u, oldest->wire_len);
    TEST_ASSERT_FALSE(oldest->truncated);

    const wifi_capture_frame_t *newest = capture_ring_newest(&r);
    TEST_ASSERT_NOT_NULL(newest);
    TEST_ASSERT_EQUAL_UINT64(10000u, newest->timestamp_us);
    TEST_ASSERT_EQUAL_UINT8(10u, newest->data[0]);
    TEST_ASSERT_EQUAL_UINT16(4u, newest->wire_len);
    TEST_ASSERT_EQUAL_UINT8(11u, newest->channel);
    TEST_ASSERT_EQUAL_INT8(-50, newest->rssi);
}

static void test_ring_push_copy_and_errors(void)
{
    wifi_capture_ring_t r;
    capture_ring_init(&r);
    wifi_capture_frame_t f;
    uint8_t data[3] = {0x01, 0x02, 0x03};
    TEST_ASSERT_EQUAL(AKN_OK, capture_frame_set(&f, data, sizeof data, 5u, -60, 9u, 42u, true));
    TEST_ASSERT_EQUAL(AKN_OK, capture_ring_push(&r, &f));
    TEST_ASSERT_EQUAL_UINT32(1u, capture_ring_len(&r));
    TEST_ASSERT_EQUAL_MEMORY(&f, capture_ring_at(&r, 0u), sizeof f);

    uint32_t head = r.head;
    uint32_t count = r.count;
    uint8_t bad[2] = {0, 0};
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      capture_ring_push_raw(&r, bad, 2u, 1u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL_UINT32(head, r.head);
    TEST_ASSERT_EQUAL_UINT32(count, r.count);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, capture_ring_push(&r, NULL));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, capture_ring_push(NULL, &f));
}

typedef struct {
    uint32_t seen;
    uint32_t stop_after;
    uint32_t last_ts;
} visit_ctx_t;

static bool visit_cb(const wifi_capture_frame_t *f, void *ctx)
{
    visit_ctx_t *v = ctx;
    TEST_ASSERT_EQUAL_UINT64(v->last_ts + 1000u, f->timestamp_us);
    v->last_ts = (uint32_t)f->timestamp_us;
    v->seen++;
    return v->seen < v->stop_after;
}

static void test_ring_visit_no_copy(void)
{
    wifi_capture_ring_t r;
    capture_ring_init(&r);
    for (uint32_t i = 0; i < WIFI_CAPTURE_FRAME_RING + 2u; i++) {
        uint8_t b = (uint8_t)i;
        TEST_ASSERT_EQUAL(
            AKN_OK, capture_ring_push_raw(&r, &b, 1u, 1u, -40, 1u, (uint64_t)i * 1000u, false));
    }
    visit_ctx_t v = {.seen = 0u, .stop_after = 5u, .last_ts = 1000u};
    /* Oldest survivor after 10 pushes of an 8-ring is i=2 (timestamp 2000). */
    TEST_ASSERT_EQUAL_UINT32(5u, capture_ring_visit(&r, visit_cb, &v));
    TEST_ASSERT_EQUAL_UINT32(5u, v.seen);
    TEST_ASSERT_EQUAL_UINT32(6000u, v.last_ts);

    visit_ctx_t all = {.seen = 0u, .stop_after = 100u, .last_ts = 1000u};
    TEST_ASSERT_EQUAL_UINT32(WIFI_CAPTURE_FRAME_RING, capture_ring_visit(&r, visit_cb, &all));
    TEST_ASSERT_EQUAL_UINT32(WIFI_CAPTURE_FRAME_RING, all.seen);
    TEST_ASSERT_EQUAL_UINT32(9000u, all.last_ts);

    TEST_ASSERT_EQUAL_UINT32(0u, capture_ring_visit(&r, NULL, &all));
    TEST_ASSERT_EQUAL_UINT32(0u, capture_ring_visit(NULL, visit_cb, &all));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_record_layout_and_truncation);
    RUN_TEST(test_ring_overwrites_oldest);
    RUN_TEST(test_ring_push_copy_and_errors);
    RUN_TEST(test_ring_visit_no_copy);
    return UNITY_END();
}
