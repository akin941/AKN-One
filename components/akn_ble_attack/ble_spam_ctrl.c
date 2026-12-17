/*
 * ble_spam_ctrl.c — pure BLE advertising-spam controller and presets
 * (ble_spam_ctrl.h, TASKS.md AKN-0011, ADR-0061). No ESP-IDF header, no
 * clock, no radio call: timestamps come from the caller and the TX callback
 * puts a built payload on the air. Payloads come from AKN-0010's adv_build,
 * limits from adv_policy and the single-radio arbiter.
 */
#include "ble_spam_ctrl.h"

#include <string.h>

/* Neutral example names — deliberately not real brand names. */
static const char *const k_names[] = {
    "Akn Sensor", "Lab Beacon", "Test Node",   "Demo Device",
    "Sample Tag", "BLE Demo",   "Node Alpha",  "Bench Kit",
};
#define SPAM_NAME_COUNT (sizeof k_names / sizeof k_names[0])

/* Public assigned-number 16-bit service UUIDs grouped three per frame. */
static const uint16_t k_uuid16_groups[][3] = {
    {0x180Fu, 0x180Au, 0x180Du}, /* Battery, Device Info, Heart Rate */
    {0x181Au, 0x1809u, 0x1812u}, /* Env Sensing, Thermometer, HID */
    {0x181Cu, 0x181Eu, 0x1826u}, /* User Data, Body Comp, Fitness */
    {0x1800u, 0x1801u, 0x1811u}, /* Generic Access/Attribute, Alert */
};
#define SPAM_UUID16_GROUPS (sizeof k_uuid16_groups / sizeof k_uuid16_groups[0])

/* Neutral example 128-bit UUIDs (canonical/on-air byte order as supplied). */
static const uint8_t k_uuid128[][16] = {
    {0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77,
     0x88, 0x99, 0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF},
    {0x0F, 0x1E, 0x2D, 0x3C, 0x4B, 0x5A, 0x69, 0x78,
     0x87, 0x96, 0xA5, 0xB4, 0xC3, 0xD2, 0xE1, 0xF0},
};
#define SPAM_UUID128_COUNT (sizeof k_uuid128 / sizeof k_uuid128[0])

#define SPAM_SEED(cfg) ((cfg)->seed != 0u ? (cfg)->seed : BLE_SPAM_DEFAULT_SEED)

void ble_spam_cfg_default(ble_spam_cfg_t *cfg, ble_spam_mode_t mode)
{
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    cfg->mode = mode;
    cfg->req.interval_ms = 250u;
    cfg->req.duration_ms = 5000u;
    cfg->req.burst = BLE_SPAM_MAX_BURST;

    static const uint8_t k_ibeacon_uuid[BLE_SPAM_IBEACON_UUID_LEN] = {
        0x01, 0x02, 0x03, 0x04, 0x05, 0x06, 0x07, 0x08,
        0x09, 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x10,
    };
    memcpy(cfg->ibeacon_uuid, k_ibeacon_uuid, sizeof k_ibeacon_uuid);
    cfg->ibeacon_major = 1u;
    cfg->ibeacon_minor = 1u;
    cfg->ibeacon_tx = -20;

    cfg->eddystone_url = "https://example.com/";
    cfg->eddystone_tx = -20;
    for (size_t i = 0; i < BLE_SPAM_EDDY_NS_LEN; i++) {
        cfg->eddystone_ns[i] = (uint8_t)i;
    }
    for (size_t i = 0; i < BLE_SPAM_EDDY_INST_LEN; i++) {
        cfg->eddystone_instance[i] = (uint8_t)(0xA0u + i);
    }
    cfg->eddystone_instance[BLE_SPAM_EDDY_INST_LEN - 1u] = 0xA5u;
    cfg->seed = BLE_SPAM_DEFAULT_SEED;
}

/* Finish a payload built into the local 31-octet scratch. */
static size_t finish_payload(const uint8_t *scratch, size_t len, uint8_t *out, size_t cap)
{
    if (len == 0u || out == NULL || cap < len) {
        return 0u;
    }
    memcpy(out, scratch, len);
    return len;
}

size_t ble_spam_build_payload(const ble_spam_cfg_t *cfg, uint32_t seq, uint32_t rng, uint8_t *out,
                              size_t cap)
{
    if (cfg == NULL || out == NULL || cap == 0u) {
        return 0u;
    }
    uint32_t r = rng != 0u ? rng : BLE_SPAM_DEFAULT_SEED;
    uint8_t ad[AKN_BLE_ADV_MAX];
    size_t n = 0u;

    switch (cfg->mode) {
        case BLE_SPAM_MODE_ADV_FLOOD: {
            n = ble_adv_ad_flags(ad, 0u, sizeof ad, BLE_AD_FLAG_DEFAULT);
            if (n == 0u) {
                return 0u;
            }
            uint32_t pick = r % 4u;
            uint32_t sel = (r >> 8) & 0xFFu;
            if (pick == 0u) {
                const uint16_t *g = k_uuid16_groups[sel % SPAM_UUID16_GROUPS];
                n = ble_adv_ad_uuid16(ad, n, sizeof ad, g, 3u, true);
            } else if (pick == 1u) {
                n = ble_adv_ad_uuid128(ad, n, sizeof ad, k_uuid128[sel % SPAM_UUID128_COUNT], 1u,
                                       true);
            } else if (pick == 2u) {
                const char *name = k_names[sel % SPAM_NAME_COUNT];
                n = ble_adv_ad_name(ad, n, sizeof ad, name, strlen(name), true);
            } else {
                uint8_t data[4] = {(uint8_t)(r >> 24), (uint8_t)(r >> 16), (uint8_t)(r >> 8),
                                   (uint8_t)r};
                n = ble_adv_ad_mfg(ad, n, sizeof ad, 0xFFFFu, data, sizeof data);
            }
            return finish_payload(ad, n, out, cap);
        }
        case BLE_SPAM_MODE_UUID_SPAM: {
            n = ble_adv_ad_flags(ad, 0u, sizeof ad, BLE_AD_FLAG_DEFAULT);
            if (n == 0u) {
                return 0u;
            }
            bool uuid128 = (seq & 1u) != 0u;
            uint32_t idx = seq / 2u;
            if (uuid128) {
                n = ble_adv_ad_uuid128(ad, n, sizeof ad, k_uuid128[idx % SPAM_UUID128_COUNT], 1u,
                                       true);
            } else {
                const uint16_t *g = k_uuid16_groups[idx % SPAM_UUID16_GROUPS];
                n = ble_adv_ad_uuid16(ad, n, sizeof ad, g, 3u, true);
            }
            return finish_payload(ad, n, out, cap);
        }
        case BLE_SPAM_MODE_NAME_SPOOF: {
            const char *name = k_names[seq % SPAM_NAME_COUNT];
            n = ble_adv_ad_flags(ad, 0u, sizeof ad, BLE_AD_FLAG_DEFAULT);
            if (n == 0u) {
                return 0u;
            }
            n = ble_adv_ad_name(ad, n, sizeof ad, name, strlen(name), true);
            return finish_payload(ad, n, out, cap);
        }
        case BLE_SPAM_MODE_IBEACON: {
            n = ble_adv_build_ibeacon(ad, sizeof ad, cfg->ibeacon_uuid, cfg->ibeacon_major,
                                      cfg->ibeacon_minor, cfg->ibeacon_tx);
            return finish_payload(ad, n, out, cap);
        }
        case BLE_SPAM_MODE_EDDYSTONE: {
            if ((seq & 1u) == 0u) {
                n = ble_adv_build_eddystone_url(ad, sizeof ad, cfg->eddystone_tx,
                                                cfg->eddystone_url);
            } else {
                n = ble_adv_build_eddystone_uid(ad, sizeof ad, cfg->eddystone_tx,
                                                cfg->eddystone_ns, cfg->eddystone_instance);
            }
            return finish_payload(ad, n, out, cap);
        }
    }
    return 0u;
}

void ble_spam_ctrl_init(ble_spam_ctrl_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
        c->state = BLE_SPAM_STATE_IDLE;
        c->stop_reason = BLE_SPAM_STOP_NONE;
        ble_radio_arbiter_init(&c->radio);
    }
}

void ble_spam_ctrl_reset(ble_spam_ctrl_t *c)
{
    ble_spam_ctrl_init(c);
}

akn_err_t ble_spam_ctrl_confirm(ble_spam_ctrl_t *c, const ble_spam_cfg_t *cfg)
{
    if (c == NULL || cfg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state == BLE_SPAM_STATE_CONFIRMED || c->state == BLE_SPAM_STATE_RUNNING) {
        return AKN_ERR_STATE;
    }
    if (cfg->mode != BLE_SPAM_MODE_ADV_FLOOD && cfg->mode != BLE_SPAM_MODE_UUID_SPAM &&
        cfg->mode != BLE_SPAM_MODE_NAME_SPOOF && cfg->mode != BLE_SPAM_MODE_IBEACON &&
        cfg->mode != BLE_SPAM_MODE_EDDYSTONE) {
        return AKN_ERR_INVALID_ARG;
    }
    ble_adv_effective_t eff;
    akn_err_t err = ble_adv_policy_apply(&cfg->req, &eff);
    if (err != AKN_OK) {
        return err;
    }
    if (eff.duration_ms < BLE_SPAM_MIN_DURATION_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t probe[AKN_BLE_ADV_MAX];
    if (ble_spam_build_payload(cfg, 0u, SPAM_SEED(cfg), probe, sizeof probe) == 0u) {
        return AKN_ERR_INVALID_ARG;
    }

    /* Keep the arbiter: its cool-down and start-rate history spans runs. */
    c->cfg = *cfg;
    c->eff = eff;
    c->stop_reason = BLE_SPAM_STOP_NONE;
    c->started_us = 0u;
    c->next_due_us = 0u;
    c->last_tick_us = 0u;
    c->adv_sent = 0u;
    c->tx_calls = 0u;
    c->tx_errors = 0u;
    c->elapsed_ms = 0u;
    c->remaining_ms = eff.duration_ms;
    c->rng = SPAM_SEED(cfg);
    c->seq = 0u;
    c->last_ad_len = 0u;
    c->have_last_ad = false;
    c->state = BLE_SPAM_STATE_CONFIRMED;
    return AKN_OK;
}

akn_err_t ble_spam_ctrl_start(ble_spam_ctrl_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != BLE_SPAM_STATE_CONFIRMED) {
        return AKN_ERR_STATE;
    }
    ble_adv_effective_t eff;
    akn_err_t err =
        ble_radio_adv_begin(&c->radio, &c->cfg.req, (uint32_t)(now_us / 1000u), &eff);
    if (err != AKN_OK) {
        return err;
    }
    c->eff = eff;
    c->state = BLE_SPAM_STATE_RUNNING;
    c->stop_reason = BLE_SPAM_STOP_NONE;
    c->started_us = now_us;
    c->next_due_us = now_us;
    c->last_tick_us = now_us;
    c->adv_sent = 0u;
    c->tx_calls = 0u;
    c->tx_errors = 0u;
    c->elapsed_ms = 0u;
    c->remaining_ms = eff.duration_ms;
    c->rng = SPAM_SEED(&c->cfg);
    c->seq = 0u;
    c->last_ad_len = 0u;
    c->have_last_ad = false;
    return AKN_OK;
}

static void stop_with(ble_spam_ctrl_t *c, uint64_t now_us, ble_spam_stop_reason_t reason)
{
    uint64_t elapsed_us = now_us >= c->started_us ? now_us - c->started_us : 0u;
    uint64_t duration_us = (uint64_t)c->eff.duration_ms * 1000u;
    if (elapsed_us > duration_us) {
        elapsed_us = duration_us;
    }
    c->elapsed_ms = (uint32_t)(elapsed_us / 1000u);
    c->remaining_ms = c->eff.duration_ms - c->elapsed_ms;
    c->last_tick_us = now_us;
    c->stop_reason = reason;
    c->state = BLE_SPAM_STATE_STOPPED;
    (void)ble_radio_adv_stop(&c->radio, (uint32_t)(now_us / 1000u));
}

static akn_err_t stop_error(ble_spam_ctrl_t *c, uint64_t now_us, akn_err_t err)
{
    stop_with(c, now_us, BLE_SPAM_STOP_ERROR);
    return err;
}

/* xorshift32, same generator as the Wi-Fi flood controller. */
static uint32_t rng_next(uint32_t *state)
{
    uint32_t x = *state != 0u ? *state : BLE_SPAM_DEFAULT_SEED;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

akn_err_t ble_spam_ctrl_tick(ble_spam_ctrl_t *c, uint64_t now_us, ble_spam_tx_fn tx, void *ctx)
{
    if (c == NULL || tx == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state != BLE_SPAM_STATE_RUNNING) {
        return AKN_ERR_STATE;
    }
    if (now_us < c->started_us) {
        return AKN_ERR_INVALID_ARG;
    }

    uint64_t elapsed_us = now_us - c->started_us;
    uint64_t duration_us = (uint64_t)c->eff.duration_ms * 1000u;
    if (elapsed_us >= duration_us) {
        stop_with(c, now_us, BLE_SPAM_STOP_DONE);
        return AKN_OK;
    }

    c->last_tick_us = now_us;
    c->elapsed_ms = (uint32_t)(elapsed_us / 1000u);
    c->remaining_ms = (uint32_t)((duration_us - elapsed_us) / 1000u);

    if (now_us >= c->next_due_us) {
        uint8_t ad[AKN_BLE_ADV_MAX];
        size_t len = ble_spam_build_payload(&c->cfg, c->seq, c->rng, ad, sizeof ad);
        if (len == 0u) {
            return stop_error(c, now_us, AKN_ERR_INVALID_ARG);
        }
        bool changed = !c->have_last_ad || len != c->last_ad_len ||
                       memcmp(ad, c->last_ad, len) != 0;
        if (changed && c->seq != 0u) {
            /* The first configuration was counted by ble_radio_adv_begin(). */
            akn_err_t renew = ble_radio_adv_renew_payload(&c->radio);
            if (renew == AKN_ERR_BUSY) {
                stop_with(c, now_us, BLE_SPAM_STOP_BURST);
                return AKN_OK;
            }
            if (renew != AKN_OK) {
                return stop_error(c, now_us, renew);
            }
        }
        c->tx_calls++;
        akn_err_t err = tx(ctx, &c->eff, ad, len);
        if (err != AKN_OK) {
            c->tx_errors++;
            return stop_error(c, now_us, err);
        }
        c->adv_sent++;
        memcpy(c->last_ad, ad, len);
        c->last_ad_len = len;
        c->have_last_ad = true;
        c->seq++;
        (void)rng_next(&c->rng);
        c->next_due_us = now_us + (uint64_t)c->eff.interval_ms * 1000u;
    }
    return AKN_OK;
}

bool ble_spam_ctrl_stop(ble_spam_ctrl_t *c, uint64_t now_us, ble_spam_stop_reason_t reason)
{
    if (c == NULL) {
        return false;
    }
    if (c->state == BLE_SPAM_STATE_CONFIRMED) {
        c->state = BLE_SPAM_STATE_IDLE;
        c->stop_reason = BLE_SPAM_STOP_NONE;
        return true;
    }
    if (c->state != BLE_SPAM_STATE_RUNNING) {
        return false;
    }
    if (reason == BLE_SPAM_STOP_NONE) {
        reason = BLE_SPAM_STOP_USER;
    }
    stop_with(c, now_us, reason);
    return true;
}

bool ble_spam_ctrl_stop_user(ble_spam_ctrl_t *c, uint64_t now_us)
{
    return ble_spam_ctrl_stop(c, now_us, BLE_SPAM_STOP_USER);
}

akn_err_t ble_spam_ctrl_scan_begin(ble_spam_ctrl_t *c)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return ble_radio_scan_begin(&c->radio);
}

void ble_spam_ctrl_scan_end(ble_spam_ctrl_t *c)
{
    if (c != NULL) {
        ble_radio_scan_end(&c->radio);
    }
}

akn_err_t ble_spam_ctrl_connect_begin(ble_spam_ctrl_t *c)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return ble_radio_connect_begin(&c->radio);
}

void ble_spam_ctrl_connect_end(ble_spam_ctrl_t *c)
{
    if (c != NULL) {
        ble_radio_connect_end(&c->radio);
    }
}

ble_radio_mode_t ble_spam_ctrl_radio_mode(const ble_spam_ctrl_t *c)
{
    return c == NULL ? BLE_RADIO_IDLE : ble_radio_mode(&c->radio);
}

const char *ble_spam_state_str(ble_spam_state_t state)
{
    switch (state) {
        case BLE_SPAM_STATE_IDLE:
            return "idle";
        case BLE_SPAM_STATE_CONFIRMED:
            return "confirmed";
        case BLE_SPAM_STATE_RUNNING:
            return "running";
        case BLE_SPAM_STATE_STOPPED:
            return "stopped";
    }
    return "?";
}

const char *ble_spam_stop_reason_str(ble_spam_stop_reason_t reason)
{
    switch (reason) {
        case BLE_SPAM_STOP_NONE:
            return "none";
        case BLE_SPAM_STOP_DONE:
            return "done";
        case BLE_SPAM_STOP_USER:
            return "user";
        case BLE_SPAM_STOP_ERROR:
            return "error";
        case BLE_SPAM_STOP_BURST:
            return "burst";
    }
    return "?";
}

const char *ble_spam_mode_str(ble_spam_mode_t mode)
{
    switch (mode) {
        case BLE_SPAM_MODE_ADV_FLOOD:
            return "adv_flood";
        case BLE_SPAM_MODE_UUID_SPAM:
            return "uuid_spam";
        case BLE_SPAM_MODE_NAME_SPOOF:
            return "name_spoof";
        case BLE_SPAM_MODE_IBEACON:
            return "ibeacon";
        case BLE_SPAM_MODE_EDDYSTONE:
            return "eddystone";
    }
    return "?";
}
