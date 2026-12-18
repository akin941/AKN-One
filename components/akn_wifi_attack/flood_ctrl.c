/*
 * flood_ctrl.c — pure beacon-spam / probe-request-flood controller
 * (flood_ctrl.h, TASKS.md AKN-0007, ADR-0058). No ESP-IDF header, no clock,
 * no radio call: the caller supplies timestamps, a TX callback and a channel
 * callback. Bounds and state are checked before any frame is handed out.
 */
#include "flood_ctrl.h"

#include <string.h>

#include "akn_wifi_attack.h"

/* The fixed source/BSSID MAC for non-random modes: locally administered,
 * unicast (02:41:4b:4e:57:31). */
static const dot11_mac_t k_fixed_mac = {{0x02u, 0x41u, 0x4Bu, 0x4Eu, 0x57u, 0x31u}};

#define FLOOD_BEACON_INTERVAL DOT11_BEACON_INTERVAL_DEFAULT
#define FLOOD_CAPABILITY DOT11_CAP_ESS

/* Built-in neutral variant presets (AKN-0024, ADR-0073). */
static const char k_rsn_ssid[] = "AKN-RSN";
#define FLOOD_RSN_SSID_LEN 7u

static const uint8_t k_utf8_ssids[][DOT11_SSID_MAX] = {
    {'A', 'K', 'N', '-', 'T', 'E', 'S', 'T', '-', 0xC3u, 0x9Cu}, /* "AKN-TEST-Ü" */
    {'A', 'K', 'N', '-', 0xF0u, 0x9Fu, 0x93u, 0xA1u},            /* "AKN-📡" (4-byte UTF-8) */
};
static const uint8_t k_utf8_lens[] = {11u, 8u};
#define FLOOD_UTF8_COUNT (sizeof k_utf8_lens / sizeof k_utf8_lens[0])

static bool cfg_valid(const flood_cfg_t *cfg)
{
    switch (cfg->mode) {
        case FLOOD_MODE_BEACON_FIXED:
        case FLOOD_MODE_BEACON_RANDOM:
        case FLOOD_MODE_PROBE_WILDCARD:
        case FLOOD_MODE_PROBE_LIST:
        case FLOOD_MODE_BEACON_RSN_LOOK:
        case FLOOD_MODE_BEACON_HIDDEN:
        case FLOOD_MODE_BEACON_UTF8:
        case FLOOD_MODE_PROBE_MIX:
            break;
        default:
            return false;
    }
    if (cfg->interval_ms < FLOOD_MIN_INTERVAL_MS || cfg->interval_ms > FLOOD_MAX_INTERVAL_MS) {
        return false;
    }
    if (cfg->duration_ms < FLOOD_MIN_DURATION_MS || cfg->duration_ms > FLOOD_MAX_DURATION_MS) {
        return false;
    }
    if (cfg->channel_dwell_ms < FLOOD_MIN_DWELL_MS ||
        cfg->channel_dwell_ms > FLOOD_MAX_DWELL_MS) {
        return false;
    }
    if (cfg->channel_count == 0u || cfg->channel_count > FLOOD_MAX_CHANNELS) {
        return false;
    }
    for (uint8_t i = 0; i < cfg->channel_count; i++) {
        if (cfg->channels[i] < 1u || cfg->channels[i] > 14u) {
            return false;
        }
    }
    if (cfg->ssid_count > FLOOD_MAX_SSIDS) {
        return false;
    }
    for (uint8_t i = 0; i < cfg->ssid_count; i++) {
        if (cfg->ssids[i].len > FLOOD_SSID_MAX) {
            return false;
        }
    }
    if ((cfg->mode == FLOOD_MODE_BEACON_FIXED || cfg->mode == FLOOD_MODE_PROBE_LIST ||
         cfg->mode == FLOOD_MODE_PROBE_MIX) &&
        cfg->ssid_count == 0u) {
        return false;
    }
    return true;
}

void flood_ctrl_init(flood_ctrl_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
        c->state = FLOOD_STATE_IDLE;
        c->stop_reason = FLOOD_STOP_NONE;
    }
}

void flood_ctrl_reset(flood_ctrl_t *c)
{
    flood_ctrl_init(c);
}

akn_err_t flood_ctrl_confirm(flood_ctrl_t *c, const flood_cfg_t *cfg)
{
    if (c == NULL || cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state == FLOOD_STATE_CONFIRMED || c->state == FLOOD_STATE_RUNNING) {
        return AKN_ERR_STATE;
    }
    if (!cfg_valid(cfg)) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(c, 0, sizeof(*c));
    c->cfg = *cfg;
    c->state = FLOOD_STATE_CONFIRMED;
    c->stop_reason = FLOOD_STOP_NONE;
    return AKN_OK;
}

akn_err_t flood_ctrl_start(flood_ctrl_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != FLOOD_STATE_CONFIRMED) {
        return AKN_ERR_STATE;
    }
    c->state = FLOOD_STATE_RUNNING;
    c->stop_reason = FLOOD_STOP_NONE;
    c->started_us = now_us;
    c->next_due_us = now_us;
    c->next_hop_us = now_us + (uint64_t)c->cfg.channel_dwell_ms * 1000u;
    c->last_tick_us = now_us;
    c->frames_sent = 0u;
    c->tx_calls = 0u;
    c->tx_errors = 0u;
    c->channel_switches = 0u;
    c->elapsed_ms = 0u;
    c->remaining_ms = c->cfg.duration_ms;
    c->channel_index = 0u;
    c->current_channel = c->cfg.channels[0];
    c->ssid_index = 0u;
    c->frame_index = 0u;
    c->channel_applied = false;
    c->rng = c->cfg.seed != 0u ? c->cfg.seed : FLOOD_RNG_DEFAULT_SEED;
    return AKN_OK;
}

static void stop_with(flood_ctrl_t *c, uint64_t now_us, flood_stop_reason_t reason)
{
    uint64_t elapsed_us = now_us >= c->started_us ? now_us - c->started_us : 0u;
    uint64_t duration_us = (uint64_t)c->cfg.duration_ms * 1000u;
    if (elapsed_us > duration_us) {
        elapsed_us = duration_us;
    }
    c->elapsed_ms = (uint32_t)(elapsed_us / 1000u);
    c->remaining_ms = c->cfg.duration_ms - c->elapsed_ms;
    c->last_tick_us = now_us;
    c->stop_reason = reason;
    c->state = FLOOD_STATE_STOPPED;
}

static akn_err_t stop_error(flood_ctrl_t *c, uint64_t now_us, akn_err_t err)
{
    stop_with(c, now_us, FLOOD_STOP_ERROR);
    return err;
}

uint32_t flood_rng_next(uint32_t *state)
{
    if (state == NULL) {
        return 0u;
    }
    uint32_t x = *state;
    if (x == 0u) {
        x = FLOOD_RNG_DEFAULT_SEED;
    }
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

uint8_t flood_random_ssid(uint32_t *rng, uint8_t out[FLOOD_SSID_MAX])
{
    if (rng == NULL || out == NULL) {
        return 0u;
    }
    const uint32_t span =
        (uint32_t)(FLOOD_RANDOM_SSID_MAX_LEN - FLOOD_RANDOM_SSID_MIN_LEN) + 1u;
    uint8_t len = (uint8_t)(FLOOD_RANDOM_SSID_MIN_LEN + (flood_rng_next(rng) % span));
    for (uint8_t i = 0; i < len; i++) {
        out[i] = (uint8_t)FLOOD_SSID_ALPHABET[flood_rng_next(rng) % FLOOD_SSID_ALPHABET_LEN];
    }
    return len;
}

static void random_mac(uint32_t *rng, dot11_mac_t *m)
{
    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        m->a[i] = (uint8_t)(flood_rng_next(rng) >> 24);
    }
    m->a[0] = (uint8_t)((m->a[0] | 0x02u) & 0xFEu); /* unicast, locally administered */
}

/* Build the next frame for the current mode. Advances the list index or the
 * RNG state. Returns the frame length, 0 on a build failure. */
static size_t build_frame(flood_ctrl_t *c, uint8_t *out, size_t cap, uint64_t elapsed_us)
{
    switch (c->cfg.mode) {
        case FLOOD_MODE_BEACON_FIXED: {
            const flood_ssid_t *s = &c->cfg.ssids[c->ssid_index];
            c->ssid_index = (uint8_t)((c->ssid_index + 1u) % c->cfg.ssid_count);
            return dot11_beacon_build(&k_fixed_mac, s->data, s->len, c->current_channel,
                                      FLOOD_BEACON_INTERVAL, FLOOD_CAPABILITY, elapsed_us, out,
                                      cap);
        }
        case FLOOD_MODE_BEACON_RANDOM: {
            uint8_t ssid[FLOOD_SSID_MAX];
            uint8_t len = flood_random_ssid(&c->rng, ssid);
            dot11_mac_t mac;
            random_mac(&c->rng, &mac);
            return dot11_beacon_build(&mac, ssid, len, c->current_channel, FLOOD_BEACON_INTERVAL,
                                      FLOOD_CAPABILITY, elapsed_us, out, cap);
        }
        case FLOOD_MODE_PROBE_WILDCARD:
            return dot11_probe_build(&k_fixed_mac, NULL, 0u, c->current_channel, out, cap);
        case FLOOD_MODE_PROBE_LIST: {
            const flood_ssid_t *s = &c->cfg.ssids[c->ssid_index];
            c->ssid_index = (uint8_t)((c->ssid_index + 1u) % c->cfg.ssid_count);
            return dot11_probe_build(&k_fixed_mac, s->data, s->len, c->current_channel, out, cap);
        }
        case FLOOD_MODE_BEACON_RSN_LOOK: {
            dot11_rsn_look_t look = (c->frame_index & 1u) != 0u ? DOT11_RSN_LOOK_WPA3_SAE
                                                                : DOT11_RSN_LOOK_WPA2_CCMP;
            return dot11_beacon_build_rsn_look(&k_fixed_mac, (const uint8_t *)k_rsn_ssid,
                                              (uint8_t)FLOOD_RSN_SSID_LEN, c->current_channel,
                                              FLOOD_BEACON_INTERVAL, elapsed_us, look, out, cap);
        }
        case FLOOD_MODE_BEACON_HIDDEN:
            return dot11_beacon_build_hidden(&k_fixed_mac, c->current_channel,
                                             FLOOD_BEACON_INTERVAL, FLOOD_CAPABILITY, elapsed_us,
                                             out, cap);
        case FLOOD_MODE_BEACON_UTF8: {
            size_t idx = (size_t)(c->frame_index % FLOOD_UTF8_COUNT);
            return dot11_beacon_build(&k_fixed_mac, k_utf8_ssids[idx], k_utf8_lens[idx],
                                      c->current_channel, FLOOD_BEACON_INTERVAL,
                                      FLOOD_CAPABILITY, elapsed_us, out, cap);
        }
        case FLOOD_MODE_PROBE_MIX: {
            dot11_ssid_t list[FLOOD_MAX_SSIDS];
            uint8_t count = c->cfg.ssid_count;
            if (count > FLOOD_MAX_SSIDS) {
                count = FLOOD_MAX_SSIDS;
            }
            for (uint8_t i = 0u; i < count; i++) {
                list[i].len = c->cfg.ssids[i].len;
                memcpy(list[i].data, c->cfg.ssids[i].data, list[i].len);
            }
            return dot11_probe_build_mixed(&k_fixed_mac, list, count, c->frame_index,
                                           c->current_channel, out, cap);
        }
    }
    return 0u;
}

akn_err_t flood_ctrl_tick(flood_ctrl_t *c, uint64_t now_us, flood_tx_fn tx,
                          flood_channel_fn channel, void *ctx)
{
    if (c == NULL || tx == NULL || channel == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != FLOOD_STATE_RUNNING) {
        return AKN_ERR_STATE;
    }
    if (now_us < c->started_us) {
        return AKN_ERR_INVALID_ARG;
    }

    uint64_t elapsed_us = now_us - c->started_us;
    uint64_t duration_us = (uint64_t)c->cfg.duration_ms * 1000u;
    if (elapsed_us >= duration_us) {
        bool stalled = elapsed_us > duration_us + (uint64_t)FLOOD_TIMEOUT_GRACE_MS * 1000u;
        stop_with(c, now_us, stalled ? FLOOD_STOP_TIMEOUT : FLOOD_STOP_DONE);
        return AKN_OK;
    }

    if (!c->channel_applied) {
        akn_err_t err = channel(ctx, c->current_channel);
        if (err != AKN_OK) {
            return stop_error(c, now_us, err);
        }
        c->channel_applied = true;
        c->channel_switches++;
    }

    if (c->cfg.channel_count > 1u && now_us >= c->next_hop_us) {
        uint64_t dwell_us = (uint64_t)c->cfg.channel_dwell_ms * 1000u;
        uint64_t step = elapsed_us / dwell_us;
        uint8_t idx = (uint8_t)(step % c->cfg.channel_count);
        c->next_hop_us = c->started_us + (step + 1u) * dwell_us;
        if (idx != c->channel_index) {
            c->channel_index = idx;
            c->current_channel = c->cfg.channels[idx];
            akn_err_t err = channel(ctx, c->current_channel);
            if (err != AKN_OK) {
                return stop_error(c, now_us, err);
            }
            c->channel_switches++;
        }
    }

    c->last_tick_us = now_us;
    c->elapsed_ms = (uint32_t)(elapsed_us / 1000u);
    c->remaining_ms = (uint32_t)((duration_us - elapsed_us) / 1000u);

    if (now_us >= c->next_due_us) {
        uint8_t frame[DOT11_FRAME_MAX];
        size_t len = build_frame(c, frame, sizeof frame, elapsed_us);
        if (len == 0u) {
            return stop_error(c, now_us, AKN_ERR_INVALID_ARG);
        }
        c->tx_calls++;
        akn_err_t err = tx(ctx, frame, len);
        if (err != AKN_OK) {
            c->tx_errors++;
            return stop_error(c, now_us, err);
        }
        c->frames_sent++;
        c->frame_index++;
        c->next_due_us = now_us + (uint64_t)c->cfg.interval_ms * 1000u;
    }
    return AKN_OK;
}

bool flood_ctrl_stop(flood_ctrl_t *c, uint64_t now_us, flood_stop_reason_t reason)
{
    if (c == NULL) {
        return false;
    }
    if (c->state == FLOOD_STATE_CONFIRMED) {
        c->state = FLOOD_STATE_IDLE;
        c->stop_reason = FLOOD_STOP_NONE;
        return true;
    }
    if (c->state != FLOOD_STATE_RUNNING) {
        return false;
    }
    if (reason == FLOOD_STOP_NONE) {
        reason = FLOOD_STOP_USER;
    }
    stop_with(c, now_us, reason);
    return true;
}

bool flood_ctrl_stop_user(flood_ctrl_t *c, uint64_t now_us)
{
    return flood_ctrl_stop(c, now_us, FLOOD_STOP_USER);
}

const char *flood_state_str(flood_state_t state)
{
    switch (state) {
        case FLOOD_STATE_IDLE:
            return "idle";
        case FLOOD_STATE_CONFIRMED:
            return "confirmed";
        case FLOOD_STATE_RUNNING:
            return "running";
        case FLOOD_STATE_STOPPED:
            return "stopped";
    }
    return "?";
}

const char *flood_stop_reason_str(flood_stop_reason_t reason)
{
    switch (reason) {
        case FLOOD_STOP_NONE:
            return "none";
        case FLOOD_STOP_DONE:
            return "done";
        case FLOOD_STOP_USER:
            return "user";
        case FLOOD_STOP_ERROR:
            return "error";
        case FLOOD_STOP_TIMEOUT:
            return "timeout";
    }
    return "?";
}

const char *flood_mode_str(flood_mode_t mode)
{
    switch (mode) {
        case FLOOD_MODE_BEACON_FIXED:
            return "beacon_fixed";
        case FLOOD_MODE_BEACON_RANDOM:
            return "beacon_random";
        case FLOOD_MODE_PROBE_WILDCARD:
            return "probe_wildcard";
        case FLOOD_MODE_PROBE_LIST:
            return "probe_list";
        case FLOOD_MODE_BEACON_RSN_LOOK:
            return "beacon_rsn_look";
        case FLOOD_MODE_BEACON_HIDDEN:
            return "beacon_hidden";
        case FLOOD_MODE_BEACON_UTF8:
            return "beacon_utf8";
        case FLOOD_MODE_PROBE_MIX:
            return "probe_mix";
    }
    return "unknown";
}
