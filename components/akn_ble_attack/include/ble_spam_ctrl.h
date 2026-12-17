/*
 * ble_spam_ctrl.h — pure BLE advertising-spam controller and presets
 * (TASKS.md AKN-0011, ADR-0061): the host-testable heart of feature 6.
 *
 * Five bounded modes, each built through the AKN-0010 AD builders:
 *   ADV_FLOOD     random mix of Flags+UUID16, Flags+UUID128, Flags+name and
 *                 Flags+manufacturer data
 *   UUID_SPAM     16-bit UUID list or one 128-bit UUID, alternating
 *   NAME_SPOOF    neutral/example local names cycling (no real brand names)
 *   IBEACON       complete iBeacon frame from the configured UUID/major/minor
 *   EDDYSTONE     Eddystone-URL / Eddystone-UID alternating
 *
 * Every request goes through adv_policy's clamp and the single-radio
 * arbiter: advertising is refused while the passive scan owns the radio,
 * scan begin is refused while advertising, and interval/duration/burst and
 * start-rate/cool-down limits are enforced. Time is supplied by the caller
 * (microseconds) so the whole state machine is deterministic on the host.
 * The controller never touches a radio: the TX callback puts a built payload
 * on the air and the app stops/starts the NimBLE port around it.
 *
 * State machine:
 *   IDLE --confirm()--> CONFIRMED --start()--> RUNNING
 *   RUNNING --tick() at duration--> STOPPED(done)
 *   RUNNING --tick() with no burst left--> STOPPED(burst)
 *   RUNNING --tx error--> STOPPED(error)
 *   RUNNING --stop_user()--> STOPPED(user)
 *   CONFIRMED --stop()--> IDLE
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_ble_attack.h"
#include "akn_err.h"

/* Bounds are the fixed AKN-0010 policy limits (no runtime tunable). */
#define BLE_SPAM_MIN_INTERVAL_MS AKN_BLE_ADV_MIN_INTERVAL_MS
#define BLE_SPAM_MAX_INTERVAL_MS AKN_BLE_ADV_MAX_INTERVAL_MS
#define BLE_SPAM_MIN_DURATION_MS 1000u
#define BLE_SPAM_MAX_DURATION_MS AKN_BLE_ADV_MAX_DURATION_MS
#define BLE_SPAM_MAX_BURST       AKN_BLE_ADV_MAX_BURST

#define BLE_SPAM_DEFAULT_SEED 0x9E3779B9u
#define BLE_SPAM_IBEACON_UUID_LEN 16u
#define BLE_SPAM_EDDY_NS_LEN 10u
#define BLE_SPAM_EDDY_INST_LEN 6u

typedef enum {
    BLE_SPAM_MODE_ADV_FLOOD = 0,
    BLE_SPAM_MODE_UUID_SPAM,
    BLE_SPAM_MODE_NAME_SPOOF,
    BLE_SPAM_MODE_IBEACON,
    BLE_SPAM_MODE_EDDYSTONE,
} ble_spam_mode_t;

typedef enum {
    BLE_SPAM_STATE_IDLE = 0,
    BLE_SPAM_STATE_CONFIRMED,
    BLE_SPAM_STATE_RUNNING,
    BLE_SPAM_STATE_STOPPED,
} ble_spam_state_t;

typedef enum {
    BLE_SPAM_STOP_NONE = 0,
    BLE_SPAM_STOP_DONE,  /* duration elapsed normally */
    BLE_SPAM_STOP_USER,  /* stop_user() while running */
    BLE_SPAM_STOP_ERROR, /* payload build or TX callback failed */
    BLE_SPAM_STOP_BURST, /* payload configuration burst budget exhausted */
} ble_spam_stop_reason_t;

/* Everything a run needs. Preset fields are filled by ble_spam_cfg_default()
 * for the chosen mode; the app may override them (the request bounds are
 * clamped by the policy, never accepted unchecked). */
typedef struct {
    ble_spam_mode_t mode;
    ble_adv_request_t req; /* interval_ms, duration_ms, burst */

    uint8_t ibeacon_uuid[BLE_SPAM_IBEACON_UUID_LEN];
    uint16_t ibeacon_major;
    uint16_t ibeacon_minor;
    int8_t ibeacon_tx;

    const char *eddystone_url; /* NUL-terminated http:// or https:// */
    int8_t eddystone_tx;
    uint8_t eddystone_ns[BLE_SPAM_EDDY_NS_LEN];
    uint8_t eddystone_instance[BLE_SPAM_EDDY_INST_LEN];

    uint32_t seed; /* 0 uses BLE_SPAM_DEFAULT_SEED */
} ble_spam_cfg_t;

/* Fill cfg with the mode's neutral built-in preset and a 250 ms / 5 s / 32
 * burst request. NULL is ignored. */
void ble_spam_cfg_default(ble_spam_cfg_t *cfg, ble_spam_mode_t mode);

/*
 * Build the advertisement payload for sequence number `seq` (0-based) with
 * RNG state `rng`. Fills out[0..len) and returns len (1..AKN_BLE_ADV_MAX), or
 * 0 for a bad/huge argument or a builder refusal. Deterministic for a given
 * (cfg, seq, rng). Pure.
 */
size_t ble_spam_build_payload(const ble_spam_cfg_t *cfg, uint32_t seq, uint32_t rng, uint8_t *out,
                              size_t cap);

/* Supplied by the caller for each advertisement due; places the payload on
 * the air (starting with the policy-clamped effective parameters). A
 * non-OK result stops the run with BLE_SPAM_STOP_ERROR. */
typedef akn_err_t (*ble_spam_tx_fn)(void *ctx, const ble_adv_effective_t *eff, const uint8_t *ad,
                                   size_t ad_len);

typedef struct {
    ble_spam_state_t state;
    ble_spam_stop_reason_t stop_reason;
    ble_spam_cfg_t cfg;
    ble_adv_effective_t eff;  /* policy-clamped parameters for the run */
    ble_radio_arbiter_t radio; /* scan/adv ownership + rate limits, preserved across runs */
    uint64_t started_us;
    uint64_t next_due_us;
    uint64_t last_tick_us;
    uint32_t adv_sent;      /* payloads accepted by the TX callback */
    uint32_t tx_calls;
    uint32_t tx_errors;
    uint32_t elapsed_ms;    /* run time shown, clamped to eff.duration_ms */
    uint32_t remaining_ms;  /* eff.duration_ms - elapsed_ms */
    uint32_t rng;
    uint32_t seq;
    uint8_t last_ad[AKN_BLE_ADV_MAX];
    size_t last_ad_len;
    bool have_last_ad;
} ble_spam_ctrl_t;

/* Zero the controller and its radio arbiter into IDLE. */
void ble_spam_ctrl_init(ble_spam_ctrl_t *c);

/* Validate cfg (mode, nonzero request, policy clamp, first payload builds)
 * and arm a run: IDLE/STOPPED -> CONFIRMED. The radio arbiter's rate history
 * is preserved so cool-down and start limits apply across runs. AKN_ERR_STATE
 * while already CONFIRMED/RUNNING, AKN_ERR_INVALID_ARG for bad input. */
akn_err_t ble_spam_ctrl_confirm(ble_spam_ctrl_t *c, const ble_spam_cfg_t *cfg);

/* CONFIRMED -> RUNNING at now_us. Takes the radio for advertising through
 * ble_radio_adv_begin(); AKN_ERR_BUSY while scanning, advertising, in the
 * restart cool-down or out of start budget (state stays CONFIRMED). */
akn_err_t ble_spam_ctrl_start(ble_spam_ctrl_t *c, uint64_t now_us);

/* Advance to now_us: finish at the clamped duration, otherwise when a payload
 * is due rebuild it and hand it to tx(). A changed payload configuration
 * consumes one burst slot (ble_radio_adv_renew_payload); exhausting the burst
 * stops with BLE_SPAM_STOP_BURST and releases the arbiter. Returns AKN_OK
 * while running or after a normal done/burst stop; the failing callback's
 * error after a TX failure; AKN_ERR_STATE when not RUNNING; AKN_ERR_INVALID_ARG
 * for NULL pointers or a timestamp before start. */
akn_err_t ble_spam_ctrl_tick(ble_spam_ctrl_t *c, uint64_t now_us, ble_spam_tx_fn tx, void *ctx);

/* Stop at now_us with reason (NONE is treated as USER). RUNNING -> STOPPED
 * and the advertising arbiter is released; CONFIRMED -> IDLE. Returns true
 * when the state changed. */
bool ble_spam_ctrl_stop(ble_spam_ctrl_t *c, uint64_t now_us, ble_spam_stop_reason_t reason);

/* ble_spam_ctrl_stop(..., BLE_SPAM_STOP_USER). */
bool ble_spam_ctrl_stop_user(ble_spam_ctrl_t *c, uint64_t now_us);

/* Reset to IDLE and clear the configuration, counters and rate history. */
void ble_spam_ctrl_reset(ble_spam_ctrl_t *c);

/*
 * Scan-side radio ownership on the same arbiter: scan_begin is refused with
 * AKN_ERR_BUSY while advertising owns it; scan_end never releases advertising.
 * The app calls scan_begin when it starts the passive scan and scan_end before
 * a confirmed spam run so ble_spam_ctrl_start() can take the radio.
 */
akn_err_t ble_spam_ctrl_scan_begin(ble_spam_ctrl_t *c);
void ble_spam_ctrl_scan_end(ble_spam_ctrl_t *c);

/*
 * Connection-side radio ownership on the same arbiter (AKN-0012, ADR-0062):
 * refused while scanning/advertising/connected; scan and advertising are
 * refused while a connection owns the radio. The app releases the scan
 * before calling connect_begin and releases the connection before resuming
 * the scan.
 */
akn_err_t ble_spam_ctrl_connect_begin(ble_spam_ctrl_t *c);
void ble_spam_ctrl_connect_end(ble_spam_ctrl_t *c);

/* Current radio owner (IDLE/SCAN/ADV/CONNECT). */
ble_radio_mode_t ble_spam_ctrl_radio_mode(const ble_spam_ctrl_t *c);

/* Static labels, never NULL: state, stop reason and mode names
 * ("adv_flood"/"uuid_spam"/"name_spoof"/"ibeacon"/"eddystone"). */
const char *ble_spam_state_str(ble_spam_state_t state);
const char *ble_spam_stop_reason_str(ble_spam_stop_reason_t reason);
const char *ble_spam_mode_str(ble_spam_mode_t mode);
