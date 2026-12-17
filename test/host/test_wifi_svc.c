/*
 * test_wifi_svc.c — the pure Wi-Fi analysis step (TASKS.md AKN-1004,
 * ADR-0027; AKN-0004, ADR-0052): one received frame is dissected and folded
 * into the survey, the capture summaries, the full-frame ring and the
 * channel/RSSI history. Built from the dissector and survey/capture/history
 * cores; feeds a spec-derived beacon and checks aggregates, full-frame
 * capture, truncation flagging and hop advancement. Pure, no I/O.
 */
#include <string.h>

#include "unity.h"
#include "wifi_svc.h"

void setUp(void)
{}
void tearDown(void)
{}

/* A beacon (SSID "LabAP", DS channel 6, BSSID 00:11:22:33:44:55, seq 256). */
static const uint8_t k_beacon[] = {
    0x80, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x11, 0x22,
    0x33, 0x44, 0x55, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x10, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x01, 0x00, 0x00, 0x05, 'L',
    'a',  'b',  'A',  'P',  0x01, 0x04, 0x82, 0x84, 0x8b, 0x96, 0x03, 0x01, 0x06,
};
static const uint8_t k_bssid[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};

/* The beacon plus a 100-byte vendor IE: a valid 154-byte frame (> old 128 bound). */
static size_t make_long_beacon(uint8_t *out, size_t cap)
{
    size_t n = sizeof k_beacon;
    TEST_ASSERT_TRUE(cap >= n + 2u + 100u);
    memcpy(out, k_beacon, n);
    out[n++] = 0xDD; /* vendor-specific IE */
    out[n++] = 100u; /* IE length */
    memset(out + n, 0, 100u);
    n += 100u;
    TEST_ASSERT_EQUAL_size_t(sizeof k_beacon + 2u + 100u, n);
    return n;
}

static void test_counts_a_beacon(void)
{
    wifi_svc_t s;
    wifi_svc_init(&s);
    /* The radio reports channel 11, but the beacon's DS channel 6 wins. */
    TEST_ASSERT_EQUAL(AKN_OK, wifi_svc_on_frame(&s, k_beacon, sizeof k_beacon, -42, 11));
    TEST_ASSERT_EQUAL_UINT32(1, s.survey.chan[6 - 1].frames);
    TEST_ASSERT_EQUAL_INT8(-42, s.survey.chan[6 - 1].rssi_last);
    TEST_ASSERT_EQUAL_UINT16(1, s.survey.bssid_count);
    TEST_ASSERT_EQUAL_UINT32(1, capture_len(&s.capture));
    TEST_ASSERT_EQUAL_UINT8(0x08, s.capture.rec[0].subtype);
    TEST_ASSERT_EQUAL_UINT16(256, s.capture.rec[0].seq);
    TEST_ASSERT_EQUAL_MEMORY(k_bssid, s.capture.rec[0].bssid, 6);
    /* The full-frame path also holds the complete raw frame. */
    TEST_ASSERT_EQUAL_UINT32(1, capture_ring_len(&s.frames));
    const wifi_capture_frame_t *f = capture_ring_newest(&s.frames);
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)sizeof k_beacon, f->len);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)sizeof k_beacon, f->wire_len);
    TEST_ASSERT_FALSE(f->truncated);
    TEST_ASSERT_EQUAL_MEMORY(k_beacon, f->data, sizeof k_beacon);
}

static void test_rejects_bad_input(void)
{
    wifi_svc_t s;
    wifi_svc_init(&s);
    /* Out-of-range channel. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wifi_svc_on_frame(&s, k_beacon, sizeof k_beacon, -40, 0));
    /* Malformed frame (too short for a management header). */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wifi_svc_on_frame(&s, k_beacon, 10, -40, 6));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wifi_svc_on_frame(&s, NULL, 0, -40, 6));
    /* Nothing was counted. */
    TEST_ASSERT_EQUAL_UINT32(0, capture_len(&s.capture));
    TEST_ASSERT_EQUAL_UINT32(0, s.survey.chan[6 - 1].frames);
    TEST_ASSERT_EQUAL_UINT32(0, capture_ring_len(&s.frames));
}

static void test_data_frame_uses_radio_channel(void)
{
    wifi_svc_t s;
    wifi_svc_init(&s);
    /* A data frame carries no DS channel, so it buckets on the radio's channel. */
    static const uint8_t data[] = {
        0x08, 0x00, 0x00, 0x00, 0x00, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x00, 0x11,
        0x22, 0x33, 0x44, 0x55, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x30, 0x00,
    };
    TEST_ASSERT_EQUAL(AKN_OK, wifi_svc_on_frame(&s, data, sizeof data, -60, 9));
    TEST_ASSERT_EQUAL_UINT32(1, s.survey.chan[9 - 1].frames);
    TEST_ASSERT_EQUAL_UINT32(0, s.survey.chan[6 - 1].frames);
}

static void test_full_frame_is_captured_and_parsed(void)
{
    uint8_t big[sizeof k_beacon + 2u + 100u];
    size_t n = make_long_beacon(big, sizeof big);
    wifi_svc_t s;
    wifi_svc_init(&s);
    TEST_ASSERT_EQUAL(AKN_OK, wifi_svc_on_rx(&s, big, n, n, -42, 6, 1234567u, false));
    TEST_ASSERT_EQUAL_UINT32(1u, s.survey.chan[6 - 1].frames);
    TEST_ASSERT_EQUAL_UINT32(1u, capture_len(&s.capture));
    TEST_ASSERT_EQUAL_UINT32(0u, s.truncated_frames);
    const wifi_capture_frame_t *f = capture_ring_newest(&s.frames);
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)n, f->len);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)n, f->wire_len);
    TEST_ASSERT_EQUAL_UINT64(1234567u, f->timestamp_us);
    TEST_ASSERT_EQUAL_INT8(-42, f->rssi);
    TEST_ASSERT_EQUAL_UINT8(6u, f->channel);
    TEST_ASSERT_FALSE(f->truncated);
    TEST_ASSERT_EQUAL_MEMORY(big, f->data, n);
    /* AKN-0005: the AP entry records the capture timestamp as first/last seen. */
    const wifi_ap_t *ap = survey_find_ap(&s.survey, k_bssid);
    TEST_ASSERT_NOT_NULL(ap);
    TEST_ASSERT_EQUAL_UINT64(1234567u, ap->first_seen_us);
    TEST_ASSERT_EQUAL_UINT64(1234567u, ap->last_seen_us);
    TEST_ASSERT_EQUAL_MEMORY("LabAP", ap->ssid, 5);
    TEST_ASSERT_EQUAL_UINT8(5, ap->ssid_len);
}

static void test_truncated_input_is_flagged_never_parsed(void)
{
    uint8_t big[sizeof k_beacon + 2u + 100u];
    size_t n = make_long_beacon(big, sizeof big);
    uint8_t cut[128];
    memcpy(cut, big, sizeof cut);

    wifi_svc_t s;
    wifi_svc_init(&s);
    TEST_ASSERT_EQUAL(AKN_OK, wifi_svc_on_rx(&s, cut, sizeof cut, n, -50, 6, 500u, true));
    /* Flagged and stored for the capture path, but never parsed or counted in
     * the survey / summary ring. */
    TEST_ASSERT_EQUAL_UINT32(0u, s.survey.chan[6 - 1].frames);
    TEST_ASSERT_EQUAL_UINT32(0u, capture_len(&s.capture));
    TEST_ASSERT_EQUAL_UINT16(0u, s.survey.bssid_count);
    TEST_ASSERT_EQUAL_UINT32(1u, s.truncated_frames);
    TEST_ASSERT_EQUAL_UINT32(1u, s.history.frames);
    const wifi_capture_frame_t *f = capture_ring_newest(&s.frames);
    TEST_ASSERT_NOT_NULL(f);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)sizeof cut, f->len);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)n, f->wire_len);
    TEST_ASSERT_TRUE(f->truncated);
    TEST_ASSERT_EQUAL_UINT64(500u, f->timestamp_us);
    TEST_ASSERT_EQUAL_INT8(-50, f->rssi);
    TEST_ASSERT_EQUAL_UINT8(6u, f->channel);
    TEST_ASSERT_EQUAL_MEMORY(cut, f->data, sizeof cut);

    /* wire_len > len is treated as truncated even if the flag was not passed. */
    wifi_svc_t t;
    wifi_svc_init(&t);
    TEST_ASSERT_EQUAL(AKN_OK, wifi_svc_on_rx(&t, cut, sizeof cut, n + 1u, -50, 6, 600u, false));
    TEST_ASSERT_EQUAL_UINT32(0u, t.survey.chan[6 - 1].frames);
    TEST_ASSERT_EQUAL_UINT32(0u, capture_len(&t.capture));
    TEST_ASSERT_EQUAL_UINT32(1u, t.truncated_frames);
    TEST_ASSERT_TRUE(capture_ring_newest(&t.frames)->truncated);
    TEST_ASSERT_EQUAL_UINT16((uint16_t)(n + 1u), capture_ring_newest(&t.frames)->wire_len);
}

static void test_rx_validation_changes_nothing(void)
{
    uint8_t big[WIFI_CAPTURE_FRAME_MAX + 1u];
    memset(big, 0, sizeof big);
    wifi_svc_t s;
    wifi_svc_init(&s);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wifi_svc_on_rx(NULL, big, 24u, 24u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wifi_svc_on_rx(&s, NULL, 24u, 24u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wifi_svc_on_rx(&s, big, 0u, 0u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wifi_svc_on_rx(&s, big, WIFI_CAPTURE_FRAME_MAX + 1u,
                                     WIFI_CAPTURE_FRAME_MAX + 1u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wifi_svc_on_rx(&s, big, 24u, 23u, -40, 1u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wifi_svc_on_rx(&s, big, 24u, 24u, -40, 0u, 0u, false));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wifi_svc_on_rx(&s, big, 24u, 24u, -40, 15u, 0u, false));
    TEST_ASSERT_EQUAL_UINT32(0u, capture_ring_len(&s.frames));
    TEST_ASSERT_EQUAL_UINT32(0u, s.truncated_frames);
    TEST_ASSERT_EQUAL_UINT32(0u, wifi_history_len(&s.history));
}

static void test_hop_advance(void)
{
    wifi_svc_t s;
    wifi_svc_init(&s);
    wifi_svc_set_dwell(&s, 1000u);
    uint8_t ch = 0u;
    TEST_ASSERT_FALSE(wifi_svc_advance(&s, 999u, &ch));
    TEST_ASSERT_EQUAL_UINT8(1u, ch);
    TEST_ASSERT_EQUAL_UINT8(1u, s.survey.cur_channel);
    TEST_ASSERT_EQUAL_UINT32(0u, wifi_history_len(&s.history));

    TEST_ASSERT_TRUE(wifi_svc_advance(&s, 1000u, &ch));
    TEST_ASSERT_EQUAL_UINT8(2u, ch);
    TEST_ASSERT_EQUAL_UINT8(2u, wifi_history_channel(&s.history));
    TEST_ASSERT_EQUAL_UINT8(2u, s.survey.cur_channel);
    TEST_ASSERT_EQUAL_UINT32(1u, wifi_history_len(&s.history));

    /* channel out-pointer is optional. */
    TEST_ASSERT_TRUE(wifi_svc_advance(&s, 2000u, NULL));
    TEST_ASSERT_EQUAL_UINT8(3u, s.survey.cur_channel);
}

static void test_pinned_channel_holds_for_capture(void)
{
    wifi_svc_t s;
    wifi_svc_init(&s);
    wifi_svc_set_dwell(&s, 1000u);
    uint8_t ch = 0u;
    wifi_svc_pin_channel(&s, 6u);
    TEST_ASSERT_FALSE(wifi_svc_advance(&s, 5000u, &ch));
    TEST_ASSERT_EQUAL_UINT8(6u, ch);
    TEST_ASSERT_EQUAL_UINT8(6u, s.survey.cur_channel);
    TEST_ASSERT_EQUAL_UINT32(0u, wifi_history_len(&s.history));
    /* Out-of-range pin resumes hopping; 0 is an explicit unpin. */
    wifi_svc_pin_channel(&s, 15u);
    TEST_ASSERT_TRUE(wifi_svc_advance(&s, 6000u, &ch));
    TEST_ASSERT_EQUAL_UINT8(0u, s.pinned_channel);
    wifi_svc_pin_channel(&s, 9u);
    TEST_ASSERT_FALSE(wifi_svc_advance(&s, 7000u, &ch));
    TEST_ASSERT_EQUAL_UINT8(9u, ch);
    TEST_ASSERT_EQUAL_UINT8(9u, s.survey.cur_channel);
    wifi_svc_pin_channel(&s, 0u);
    wifi_svc_pin_channel(NULL, 6u);
    TEST_ASSERT_EQUAL_UINT8(0u, s.pinned_channel);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_counts_a_beacon);
    RUN_TEST(test_rejects_bad_input);
    RUN_TEST(test_data_frame_uses_radio_channel);
    RUN_TEST(test_full_frame_is_captured_and_parsed);
    RUN_TEST(test_truncated_input_is_flagged_never_parsed);
    RUN_TEST(test_rx_validation_changes_nothing);
    RUN_TEST(test_hop_advance);
    RUN_TEST(test_pinned_channel_holds_for_capture);
    return UNITY_END();
}
