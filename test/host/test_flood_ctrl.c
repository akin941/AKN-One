/*
 * test_flood_ctrl.c — pure beacon-spam / probe-request-flood controller
 * (flood_ctrl.h, TASKS.md AKN-0007, ADR-0058) against deterministic host
 * vectors: configuration bounds, state machine, rate math, duration and
 * timeout, channel hopping, fixed/random SSID behaviour, probe builders,
 * TX/channel error paths and counter clamping. Pure core, host-only.
 */
#include <stdbool.h>
#include <stddef.h>
#include <string.h>

#include "akn_err.h"
#include "akn_wifi_attack.h"
#include "flood_ctrl.h"
#include "unity.h"

#define MAX_TX 64u
#define MAX_CH 64u

typedef struct {
    bool fail;
    unsigned calls;
    uint8_t frames[MAX_TX][DOT11_FRAME_MAX];
    size_t lens[MAX_TX];
    /* channel callback log */
    bool fail_channel;
    unsigned ch_calls;
    uint8_t channels[MAX_CH];
} rec_t;

static akn_err_t tx_cb(void *ctx, const uint8_t *frame, size_t len)
{
    rec_t *r = ctx;
    if (r->fail) {
        return AKN_ERR_IO;
    }
    if (r->calls < MAX_TX) {
        memcpy(r->frames[r->calls], frame, len);
        r->lens[r->calls] = len;
    }
    r->calls++;
    return AKN_OK;
}

static akn_err_t ch_cb(void *ctx, uint8_t channel)
{
    rec_t *r = ctx;
    if (r->fail_channel) {
        return AKN_ERR_IO;
    }
    if (r->ch_calls < MAX_CH) {
        r->channels[r->ch_calls] = channel;
    }
    r->ch_calls++;
    return AKN_OK;
}

static void base_cfg(flood_cfg_t *cfg, flood_mode_t mode)
{
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = mode;
    cfg->channel_count = 1u;
    cfg->channels[0] = 6u;
    cfg->channel_dwell_ms = 500u;
    cfg->interval_ms = 100u;
    cfg->duration_ms = 1000u;
}

static void put_ssid(flood_ssid_t *s, const char *text)
{
    size_t n = strlen(text);
    s->len = (uint8_t)n;
    memcpy(s->data, text, n);
}

static bool ssid_ie_is(const uint8_t *frame, size_t len, const char *text)
{
    size_t skip = (frame[DOT11_OFF_FC] == 0x80u) ? DOT11_BEACON_FIXED_LEN : 0u;
    size_t p = DOT11_HDR_LEN + skip;
    size_t n = strlen(text);
    if (p + 2u + n > len) {
        return false;
    }
    return frame[p] == DOT11_IE_ID_SSID && frame[p + 1u] == n &&
           memcmp(&frame[p + 2u], text, n) == 0;
}

static uint8_t frame_channel(const uint8_t *frame, size_t len)
{
    return len >= 3u ? frame[len - 1u] : 0u;
}

void setUp(void) {}
void tearDown(void) {}

static void test_config_bounds_and_states(void)
{
    flood_ctrl_t c;
    flood_cfg_t cfg;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_STRING("idle", flood_state_str(FLOOD_STATE_IDLE));
    TEST_ASSERT_EQUAL_STRING("confirmed", flood_state_str(FLOOD_STATE_CONFIRMED));
    TEST_ASSERT_EQUAL_STRING("running", flood_state_str(FLOOD_STATE_RUNNING));
    TEST_ASSERT_EQUAL_STRING("stopped", flood_state_str(FLOOD_STATE_STOPPED));
    TEST_ASSERT_EQUAL_STRING("none", flood_stop_reason_str(FLOOD_STOP_NONE));
    TEST_ASSERT_EQUAL_STRING("done", flood_stop_reason_str(FLOOD_STOP_DONE));
    TEST_ASSERT_EQUAL_STRING("user", flood_stop_reason_str(FLOOD_STOP_USER));
    TEST_ASSERT_EQUAL_STRING("error", flood_stop_reason_str(FLOOD_STOP_ERROR));
    TEST_ASSERT_EQUAL_STRING("timeout", flood_stop_reason_str(FLOOD_STOP_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("beacon_fixed", flood_mode_str(FLOOD_MODE_BEACON_FIXED));
    TEST_ASSERT_EQUAL_STRING("beacon_random", flood_mode_str(FLOOD_MODE_BEACON_RANDOM));
    TEST_ASSERT_EQUAL_STRING("probe_wildcard", flood_mode_str(FLOOD_MODE_PROBE_WILDCARD));
    TEST_ASSERT_EQUAL_STRING("probe_list", flood_mode_str(FLOOD_MODE_PROBE_LIST));
    TEST_ASSERT_EQUAL_STRING("?", flood_stop_reason_str((flood_stop_reason_t)99));
    TEST_ASSERT_EQUAL_STRING("?", flood_state_str((flood_state_t)99));
    TEST_ASSERT_EQUAL_STRING("unknown", flood_mode_str((flood_mode_t)99));

    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(NULL, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, NULL));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_FALSE(flood_ctrl_stop(NULL, 0u, FLOOD_STOP_USER));
    TEST_ASSERT_FALSE(flood_ctrl_stop(&c, 0u, FLOOD_STOP_USER));

    /* Valid random/wildcard modes need no SSID list. */
    base_cfg(&cfg, FLOOD_MODE_BEACON_RANDOM);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_CONFIRMED, c.state);
    /* CONFIRMED can be cancelled back to IDLE with no frame. */
    TEST_ASSERT_TRUE(flood_ctrl_stop(&c, 0u, FLOOD_STOP_NONE));
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_INT(FLOOD_STOP_NONE, c.stop_reason);

    /* Every bound edge is refused before the state changes. */
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.mode = (flood_mode_t)99;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.interval_ms = FLOOD_MIN_INTERVAL_MS - 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    cfg.interval_ms = FLOOD_MAX_INTERVAL_MS + 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.duration_ms = FLOOD_MIN_DURATION_MS - 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    cfg.duration_ms = FLOOD_MAX_DURATION_MS + 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.channel_dwell_ms = FLOOD_MIN_DWELL_MS - 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    cfg.channel_dwell_ms = FLOOD_MAX_DWELL_MS + 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.channel_count = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    cfg.channel_count = FLOOD_MAX_CHANNELS + 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.channels[0] = 0u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    cfg.channels[0] = 15u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.ssid_count = FLOOD_MAX_SSIDS + 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    base_cfg(&cfg, FLOOD_MODE_BEACON_FIXED);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg)); /* no SSIDs */
    cfg.ssid_count = 1u;
    cfg.ssids[0].len = FLOOD_SSID_MAX + 1u;
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg));
    base_cfg(&cfg, FLOOD_MODE_PROBE_LIST);
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_confirm(&c, &cfg)); /* no SSIDs */
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_IDLE, c.state);

    /* Edge values are accepted. */
    base_cfg(&cfg, FLOOD_MODE_BEACON_FIXED);
    put_ssid(&cfg.ssids[0], "lab");
    cfg.ssid_count = 1u;
    cfg.interval_ms = FLOOD_MIN_INTERVAL_MS;
    cfg.duration_ms = FLOOD_MIN_DURATION_MS;
    cfg.channel_dwell_ms = FLOOD_MIN_DWELL_MS;
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, flood_ctrl_confirm(&c, &cfg)); /* already CONFIRMED */
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 500u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, flood_ctrl_start(&c, 500u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE, flood_ctrl_confirm(&c, &cfg));
    flood_ctrl_reset(&c);
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_IDLE, c.state);
    TEST_ASSERT_EQUAL_UINT32(0u, c.frames_sent);
}

static void test_tick_args_and_user_stop(void)
{
    rec_t rec;
    memset(&rec, 0, sizeof rec);
    flood_ctrl_t c;
    flood_cfg_t cfg;
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 1000000u));

    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG, flood_ctrl_tick(NULL, 1000000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          flood_ctrl_tick(&c, 1000000u, NULL, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          flood_ctrl_tick(&c, 1000000u, tx_cb, NULL, &rec));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_INVALID_ARG,
                          flood_ctrl_tick(&c, 999999u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_RUNNING, c.state);
    TEST_ASSERT_EQUAL_UINT32(0u, c.tx_calls);

    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 1000000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(1u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(1u, c.channel_switches);
    TEST_ASSERT_EQUAL_UINT32(0u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(1000u, c.remaining_ms);

    /* Stop at 1.4 s: counters update to the stop moment. */
    TEST_ASSERT_TRUE(flood_ctrl_stop_user(&c, 1400000u));
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL_INT(FLOOD_STOP_USER, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(400u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(600u, c.remaining_ms);
    TEST_ASSERT_FALSE(flood_ctrl_stop_user(&c, 1500000u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_STATE,
                          flood_ctrl_tick(&c, 1500000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(1u, c.tx_calls);

    /* Stop past the deadline clamps elapsed to the duration. */
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_TRUE(flood_ctrl_stop(&c, 5000000u, FLOOD_STOP_NONE));
    TEST_ASSERT_EQUAL_INT(FLOOD_STOP_USER, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(1000u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, c.remaining_ms);
}

static void test_rate_math_and_done(void)
{
    rec_t rec;
    memset(&rec, 0, sizeof rec);
    flood_ctrl_t c;
    flood_cfg_t cfg;
    base_cfg(&cfg, FLOOD_MODE_BEACON_FIXED);
    put_ssid(&cfg.ssids[0], "lab");
    cfg.ssid_count = 1u;
    cfg.duration_ms = 300u;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    uint64_t t0 = 1000000u;
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, t0));

    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, t0, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(1u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(0u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(300u, c.remaining_ms);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, t0 + 99000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(1u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(99u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(201u, c.remaining_ms);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, t0 + 100000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(2u, c.frames_sent);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, t0 + 150000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(2u, c.frames_sent);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, t0 + 200000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(3u, c.frames_sent);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, t0 + 299000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(3u, c.frames_sent);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, t0 + 300000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL_INT(FLOOD_STOP_DONE, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(3u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(3u, c.tx_calls);
    TEST_ASSERT_EQUAL_UINT32(300u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, c.remaining_ms);

    /* Captured beacon frames: header, timestamp = elapsed, SSID and channel. */
    TEST_ASSERT_EQUAL_size_t(DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 5u + 6u + 3u, rec.lens[0]);
    TEST_ASSERT_EQUAL_UINT8(0x80u, rec.frames[0][DOT11_OFF_FC]);
    TEST_ASSERT_EQUAL_UINT8(6u, frame_channel(rec.frames[0], rec.lens[0]));
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[0], rec.lens[0], "lab"));
    TEST_ASSERT_EQUAL_UINT8(0x00u, rec.frames[0][DOT11_OFF_BODY]);
    TEST_ASSERT_EQUAL_UINT8(0xA0u, rec.frames[1][DOT11_OFF_BODY]); /* 100000 us LE64 */
    TEST_ASSERT_EQUAL_UINT8(0x86u, rec.frames[1][DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_UINT8(0x01u, rec.frames[1][DOT11_OFF_BODY + 2u]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, rec.frames[1][DOT11_OFF_BODY + 3u]);
    TEST_ASSERT_EQUAL_UINT8(0x40u, rec.frames[2][DOT11_OFF_BODY]); /* 200000 us LE64 */
    TEST_ASSERT_EQUAL_UINT8(0x0Du, rec.frames[2][DOT11_OFF_BODY + 1u]);
    TEST_ASSERT_EQUAL_UINT8(0x03u, rec.frames[2][DOT11_OFF_BODY + 2u]);
    TEST_ASSERT_EQUAL_UINT8(0x00u, rec.frames[2][DOT11_OFF_BODY + 3u]);
    TEST_ASSERT_EQUAL_UINT8(6u, rec.frames[2][rec.lens[2] - 1u]);
}

static void test_timeout_and_errors(void)
{
    rec_t rec;
    memset(&rec, 0, sizeof rec);
    flood_ctrl_t c;
    flood_cfg_t cfg;
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.duration_ms = 100u;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    /* 1.100001 s after start: past duration + grace -> timeout. */
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 1100001u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(FLOOD_STOP_TIMEOUT, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(100u, c.elapsed_ms);
    TEST_ASSERT_EQUAL_UINT32(0u, c.remaining_ms);

    /* TX failure: STOPPED(error), one call, no frame counted. */
    memset(&rec, 0, sizeof rec);
    rec.fail = true;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, flood_ctrl_tick(&c, 0u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(FLOOD_STATE_STOPPED, c.state);
    TEST_ASSERT_EQUAL_INT(FLOOD_STOP_ERROR, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(1u, c.tx_calls);
    TEST_ASSERT_EQUAL_UINT32(1u, c.tx_errors);
    TEST_ASSERT_EQUAL_UINT32(0u, c.frames_sent);
    TEST_ASSERT_EQUAL_UINT32(1u, c.channel_switches);

    /* Channel failure: STOPPED(error) before any TX call. */
    memset(&rec, 0, sizeof rec);
    rec.fail_channel = true;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_ERR_IO, flood_ctrl_tick(&c, 0u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(FLOOD_STOP_ERROR, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(0u, c.tx_calls);
    TEST_ASSERT_EQUAL_UINT32(0u, c.channel_switches);
    TEST_ASSERT_FALSE(c.channel_applied);
}

static void test_channel_hopping_dwell(void)
{
    rec_t rec;
    memset(&rec, 0, sizeof rec);
    flood_ctrl_t c;
    flood_cfg_t cfg;
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.channels[0] = 1u;
    cfg.channels[1] = 6u;
    cfg.channels[2] = 11u;
    cfg.channel_count = 3u;
    cfg.channel_dwell_ms = 500u;
    cfg.duration_ms = 2000u;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));

    for (uint32_t i = 0u; i < 20u; i++) {
        TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, (uint64_t)i * 100000u, tx_cb, ch_cb, &rec));
    }
    TEST_ASSERT_EQUAL_UINT32(20u, c.tx_calls);
    TEST_ASSERT_EQUAL_UINT32(4u, rec.ch_calls);
    TEST_ASSERT_EQUAL_UINT8(1u, rec.channels[0]);
    TEST_ASSERT_EQUAL_UINT8(6u, rec.channels[1]);
    TEST_ASSERT_EQUAL_UINT8(11u, rec.channels[2]);
    TEST_ASSERT_EQUAL_UINT8(1u, rec.channels[3]);
    TEST_ASSERT_EQUAL_UINT32(4u, c.channel_switches);
    TEST_ASSERT_EQUAL_UINT8(1u, frame_channel(rec.frames[0], rec.lens[0]));
    TEST_ASSERT_EQUAL_UINT8(1u, frame_channel(rec.frames[4], rec.lens[4]));
    TEST_ASSERT_EQUAL_UINT8(6u, frame_channel(rec.frames[5], rec.lens[5]));
    TEST_ASSERT_EQUAL_UINT8(11u, frame_channel(rec.frames[10], rec.lens[10]));
    TEST_ASSERT_EQUAL_UINT8(1u, frame_channel(rec.frames[15], rec.lens[15]));
    TEST_ASSERT_EQUAL_UINT8(1u, frame_channel(rec.frames[19], rec.lens[19]));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 2000000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(FLOOD_STOP_DONE, c.stop_reason);
    TEST_ASSERT_EQUAL_UINT32(20u, c.tx_calls);

    /* Late tick: the hop index follows the dwell step, not tick count. */
    memset(&rec, 0, sizeof rec);
    cfg.duration_ms = 5000u;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 1250000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(2u, rec.ch_calls);
    TEST_ASSERT_EQUAL_UINT8(1u, rec.channels[0]);
    TEST_ASSERT_EQUAL_UINT8(11u, rec.channels[1]);
    TEST_ASSERT_EQUAL_UINT8(11u, c.current_channel);
    TEST_ASSERT_EQUAL_UINT8(11u, frame_channel(rec.frames[0], rec.lens[0]));
    TEST_ASSERT_EQUAL_UINT64(1500000u, c.next_hop_us);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 1400000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(2u, rec.ch_calls);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 1600000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(3u, rec.ch_calls);
    TEST_ASSERT_EQUAL_UINT8(1u, rec.channels[2]);
}

static void test_fixed_list_cycling_and_hidden_ssid(void)
{
    rec_t rec;
    memset(&rec, 0, sizeof rec);
    flood_ctrl_t c;
    flood_cfg_t cfg;
    base_cfg(&cfg, FLOOD_MODE_BEACON_FIXED);
    put_ssid(&cfg.ssids[0], "lab");
    put_ssid(&cfg.ssids[1], "guest");
    cfg.ssid_count = 2u;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 0u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 100000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 200000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT32(3u, c.tx_calls);
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[0], rec.lens[0], "lab"));
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[1], rec.lens[1], "guest"));
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[2], rec.lens[2], "lab"));
    /* Same locally administered source/BSSID on every fixed frame. */
    static const uint8_t mac[6] = {0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31};
    for (uint32_t i = 0u; i < 3u; i++) {
        TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, &rec.frames[i][DOT11_OFF_ADDR2], 6u);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, &rec.frames[i][DOT11_OFF_ADDR3], 6u);
    }
    TEST_ASSERT_EQUAL_UINT8(1u, c.ssid_index);

    /* Hidden SSID (length 0) is a valid list entry. */
    memset(&rec, 0, sizeof rec);
    put_ssid(&cfg.ssids[0], "");
    put_ssid(&cfg.ssids[1], "x");
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 0u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 100000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[0], rec.lens[0], ""));
    TEST_ASSERT_EQUAL_size_t(DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + 2u + 6u + 3u, rec.lens[0]);
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[1], rec.lens[1], "x"));
}

static void test_probe_wildcard_and_list(void)
{
    rec_t rec;
    memset(&rec, 0, sizeof rec);
    flood_ctrl_t c;
    flood_cfg_t cfg;
    base_cfg(&cfg, FLOOD_MODE_PROBE_WILDCARD);
    cfg.channels[0] = 11u;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 0u, tx_cb, ch_cb, &rec));
    size_t expect = DOT11_HDR_LEN + 2u + 2u + DOT11_RATES_LEN + 3u;
    TEST_ASSERT_EQUAL_size_t(expect, rec.lens[0]);
    TEST_ASSERT_EQUAL_UINT8(0x40u, rec.frames[0][DOT11_OFF_FC]);
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[0], rec.lens[0], ""));
    TEST_ASSERT_EQUAL_UINT8(11u, frame_channel(rec.frames[0], rec.lens[0]));
    for (size_t i = 0; i < 6u; i++) {
        TEST_ASSERT_EQUAL_UINT8(0xFFu, rec.frames[0][DOT11_OFF_ADDR1 + i]);
        TEST_ASSERT_EQUAL_UINT8(0xFFu, rec.frames[0][DOT11_OFF_ADDR3 + i]);
    }

    memset(&rec, 0, sizeof rec);
    base_cfg(&cfg, FLOOD_MODE_PROBE_LIST);
    put_ssid(&cfg.ssids[0], "A");
    put_ssid(&cfg.ssids[1], "BC");
    cfg.ssid_count = 2u;
    flood_ctrl_init(&c);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&c, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&c, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 0u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 100000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&c, 200000u, tx_cb, ch_cb, &rec));
    TEST_ASSERT_EQUAL_UINT8(0x40u, rec.frames[0][DOT11_OFF_FC]);
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[0], rec.lens[0], "A"));
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[1], rec.lens[1], "BC"));
    TEST_ASSERT_TRUE(ssid_ie_is(rec.frames[2], rec.lens[2], "A"));
    TEST_ASSERT_EQUAL_UINT8(6u, frame_channel(rec.frames[0], rec.lens[0]));
    static const uint8_t mac[6] = {0x02, 0x41, 0x4B, 0x4E, 0x57, 0x31};
    TEST_ASSERT_EQUAL_UINT8_ARRAY(mac, &rec.frames[1][DOT11_OFF_ADDR2], 6u);
}

static void test_random_beacon_and_rng(void)
{
    rec_t a;
    rec_t b;
    memset(&a, 0, sizeof a);
    memset(&b, 0, sizeof b);
    flood_ctrl_t ca;
    flood_ctrl_t cb;
    flood_cfg_t cfg;
    base_cfg(&cfg, FLOOD_MODE_BEACON_RANDOM);
    cfg.seed = 12345u;
    flood_ctrl_init(&ca);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&ca, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&ca, 0u));
    for (uint32_t i = 0u; i < 3u; i++) {
        TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&ca, (uint64_t)i * 100000u, tx_cb, ch_cb, &a));
    }
    TEST_ASSERT_EQUAL_UINT32(3u, a.calls);
    for (uint32_t i = 0u; i < 3u; i++) {
        const uint8_t *f = a.frames[i];
        size_t len = a.lens[i];
        TEST_ASSERT_EQUAL_UINT8(0x80u, f[DOT11_OFF_FC]);
        TEST_ASSERT_EQUAL_UINT8(0x02u, f[DOT11_OFF_ADDR2] & 0x03u); /* local + unicast */
        TEST_ASSERT_EQUAL_UINT8_ARRAY(&f[DOT11_OFF_ADDR2], &f[DOT11_OFF_ADDR3], 6u);
        size_t p = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN;
        TEST_ASSERT_EQUAL_UINT8(DOT11_IE_ID_SSID, f[p]);
        uint8_t slen = f[p + 1u];
        TEST_ASSERT_TRUE(slen >= FLOOD_RANDOM_SSID_MIN_LEN);
        TEST_ASSERT_TRUE(slen <= FLOOD_RANDOM_SSID_MAX_LEN);
        for (uint8_t j = 0u; j < slen; j++) {
            TEST_ASSERT_NOT_NULL(strchr(FLOOD_SSID_ALPHABET, (int)f[p + 2u + j]));
        }
        TEST_ASSERT_EQUAL_UINT8(6u, frame_channel(f, len));
    }
    /* Same seed -> byte-identical frames and the same next RNG state. */
    flood_ctrl_init(&cb);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&cb, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&cb, 0u));
    for (uint32_t i = 0u; i < 3u; i++) {
        TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&cb, (uint64_t)i * 100000u, tx_cb, ch_cb, &b));
    }
    for (uint32_t i = 0u; i < 3u; i++) {
        TEST_ASSERT_EQUAL_size_t(a.lens[i], b.lens[i]);
        TEST_ASSERT_EQUAL_UINT8_ARRAY(a.frames[i], b.frames[i], a.lens[i]);
    }
    TEST_ASSERT_EQUAL_UINT32(ca.rng, cb.rng);

    /* Seed 0 selects the default seed: same stream. */
    rec_t d;
    memset(&d, 0, sizeof d);
    rec_t e;
    memset(&e, 0, sizeof e);
    cfg.seed = 0u;
    flood_ctrl_init(&ca);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&ca, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&ca, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&ca, 0u, tx_cb, ch_cb, &d));
    cfg.seed = FLOOD_RNG_DEFAULT_SEED;
    flood_ctrl_init(&cb);
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_confirm(&cb, &cfg));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_start(&cb, 0u));
    TEST_ASSERT_EQUAL_INT(AKN_OK, flood_ctrl_tick(&cb, 0u, tx_cb, ch_cb, &e));
    TEST_ASSERT_EQUAL_size_t(d.lens[0], e.lens[0]);
    TEST_ASSERT_EQUAL_UINT8_ARRAY(d.frames[0], e.frames[0], d.lens[0]);

    /* Pure RNG and bounded SSID generator. */
    TEST_ASSERT_EQUAL_UINT32(0u, flood_rng_next(NULL));
    uint32_t zero = 0u;
    uint32_t ref = FLOOD_RNG_DEFAULT_SEED;
    uint32_t v1 = flood_rng_next(&zero);
    uint32_t v2 = flood_rng_next(&ref);
    TEST_ASSERT_EQUAL_UINT32(v2, v1);
    TEST_ASSERT_EQUAL_UINT32(ref, zero);
    TEST_ASSERT_NOT_EQUAL(v1, flood_rng_next(&zero));

    uint8_t out[FLOOD_SSID_MAX];
    TEST_ASSERT_EQUAL_UINT8(0u, flood_random_ssid(NULL, out));
    uint32_t rng = 0x12345678u;
    TEST_ASSERT_EQUAL_UINT8(0u, flood_random_ssid(&rng, NULL));
    for (int i = 0; i < 100; i++) {
        memset(out, 0xA5, sizeof out);
        uint8_t n = flood_random_ssid(&rng, out);
        for (uint8_t j = n; j < FLOOD_SSID_MAX; j++) {
            TEST_ASSERT_EQUAL_UINT8(0xA5u, out[j]); /* never writes past n */
        }
        TEST_ASSERT_TRUE(n >= FLOOD_RANDOM_SSID_MIN_LEN);
        TEST_ASSERT_TRUE(n <= FLOOD_RANDOM_SSID_MAX_LEN);
        for (uint8_t j = 0u; j < n; j++) {
            TEST_ASSERT_NOT_NULL(strchr(FLOOD_SSID_ALPHABET, (int)out[j]));
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_config_bounds_and_states);
    RUN_TEST(test_tick_args_and_user_stop);
    RUN_TEST(test_rate_math_and_done);
    RUN_TEST(test_timeout_and_errors);
    RUN_TEST(test_channel_hopping_dwell);
    RUN_TEST(test_fixed_list_cycling_and_hidden_ssid);
    RUN_TEST(test_probe_wildcard_and_list);
    RUN_TEST(test_random_beacon_and_rng);
    return UNITY_END();
}
