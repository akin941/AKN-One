/*
 * flood_ctrl.h — pure beacon-spam / probe-request-flood controller
 * (TASKS.md AKN-0007, ADR-0058): a deterministic state machine that builds
 * beacon or probe-request frames and hands them to a caller-supplied TX
 * callback on each due tick, switching channels on the configured dwell.
 *
 * No ESP-IDF header, no clock and no radio call: timestamps come from the
 * caller (the app reads akn_hal_now_us(); host tests feed a fake clock),
 * transmission and channel tuning are callbacks, so every transition,
 * counter, channel hop and byte vector is host-testable. Modes:
 *   BEACON_FIXED   beacon per fixed SSID in the list (cycling)
 *   BEACON_RANDOM  beacon with a generated random SSID and locally
 *                  administered random BSSID/TA per frame
 *   PROBE_WILDCARD probe request with the empty (wildcard) SSID
 *   PROBE_LIST     probe request per fixed SSID in the list (cycling)
 * Rate is a bounded interval (10..1000 ms), duration is bounded (<= 60 s),
 * channel hopping uses a bounded channel list (each 1..14) and dwell.
 *
 * State machine:
 *   IDLE --confirm()--> CONFIRMED --start()--> RUNNING
 *   RUNNING --tick() at deadline--> STOPPED(done)
 *   RUNNING --tick() past deadline + grace--> STOPPED(timeout)
 *   RUNNING --stop()/stop_user()--> STOPPED(user)
 *   RUNNING --build, TX or channel failure--> STOPPED(error)
 *   CONFIRMED --stop()--> IDLE (cancelled before any transmission)
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/* Fixed policy bounds: the app only offers values inside them and the
 * controller refuses anything outside. */
#define FLOOD_MIN_INTERVAL_MS 10u
#define FLOOD_MAX_INTERVAL_MS 1000u
#define FLOOD_MIN_DURATION_MS 100u
#define FLOOD_MAX_DURATION_MS 60000u
#define FLOOD_MIN_DWELL_MS 100u
#define FLOOD_MAX_DWELL_MS 10000u

/* A tick that arrives this long after the duration elapsed is reported as a
 * timeout rather than a normal completion (the caller stalled). */
#define FLOOD_TIMEOUT_GRACE_MS 1000u

#define FLOOD_MAX_SSIDS 8u
#define FLOOD_MAX_CHANNELS 14u
#define FLOOD_SSID_MAX 32u

/* Generated SSID: fixed alphabet and bounded length. */
#define FLOOD_SSID_ALPHABET "abcdefghijklmnopqrstuvwxyz0123456789"
#define FLOOD_SSID_ALPHABET_LEN 36u
#define FLOOD_RANDOM_SSID_MIN_LEN 4u
#define FLOOD_RANDOM_SSID_MAX_LEN 16u
#define FLOOD_RNG_DEFAULT_SEED 0x9E3779B9u

typedef enum {
    FLOOD_MODE_BEACON_FIXED = 0,
    FLOOD_MODE_BEACON_RANDOM,
    FLOOD_MODE_PROBE_WILDCARD,
    FLOOD_MODE_PROBE_LIST,
    /* AKN-0024 variant presets (ADR-0073): same bounds and stop policy. */
    FLOOD_MODE_BEACON_RSN_LOOK, /* RSN IE look only (WPA2 CCMP / WPA3 SAE alternating) */
    FLOOD_MODE_BEACON_HIDDEN,   /* SSID length 0 */
    FLOOD_MODE_BEACON_UTF8,     /* built-in multi-byte UTF-8 SSIDs */
    FLOOD_MODE_PROBE_MIX,       /* SSID list + wildcard mix, extended-rates IE set */
} flood_mode_t;

typedef enum {
    FLOOD_STATE_IDLE = 0,
    FLOOD_STATE_CONFIRMED,
    FLOOD_STATE_RUNNING,
    FLOOD_STATE_STOPPED,
} flood_state_t;

typedef enum {
    FLOOD_STOP_NONE = 0,
    FLOOD_STOP_DONE,    /* bounded duration elapsed normally */
    FLOOD_STOP_USER,    /* stop() / stop_user() while running */
    FLOOD_STOP_ERROR,   /* frame build, TX or channel callback failed */
    FLOOD_STOP_TIMEOUT, /* deadline passed by more than FLOOD_TIMEOUT_GRACE_MS */
} flood_stop_reason_t;

/* One SSID entry: raw octets, length 0..32 (0 is a hidden SSID). */
typedef struct {
    uint8_t len;
    uint8_t data[FLOOD_SSID_MAX];
} flood_ssid_t;

/* What to send and how. ssids/ssid_count are required (at least one entry)
 * for BEACON_FIXED and PROBE_LIST; channels/channel_count (1..14 each) are
 * always required. channel_dwell_ms is the time on each channel when
 * channel_count > 1. */
typedef struct {
    flood_mode_t mode;
    flood_ssid_t ssids[FLOOD_MAX_SSIDS];
    uint8_t ssid_count;
    uint8_t channels[FLOOD_MAX_CHANNELS];
    uint8_t channel_count;
    uint16_t channel_dwell_ms;
    uint16_t interval_ms;
    uint32_t duration_ms;
    uint32_t seed; /* RNG seed for BEACON_RANDOM; 0 uses FLOOD_RNG_DEFAULT_SEED */
} flood_cfg_t;

/* Supplied by the caller on each due tick; returns AKN_OK when the frame was
 * transmitted. A non-OK result stops the run with FLOOD_STOP_ERROR. */
typedef akn_err_t (*flood_tx_fn)(void *ctx, const uint8_t *frame, size_t len);

/* Supplied by the caller for the first channel and each hop; returns AKN_OK
 * when the radio is tuned. A non-OK result stops the run with ERROR. */
typedef akn_err_t (*flood_channel_fn)(void *ctx, uint8_t channel);

typedef struct {
    flood_state_t state;
    flood_stop_reason_t stop_reason;
    flood_cfg_t cfg;
    uint64_t started_us;    /* start() timestamp */
    uint64_t next_due_us;   /* next frame due (now + interval after a send) */
    uint64_t next_hop_us;   /* next channel hop deadline (started + k*dwell) */
    uint64_t last_tick_us;  /* latest tick/stop timestamp */
    uint32_t frames_sent;   /* frames accepted by the TX callback */
    uint32_t tx_calls;      /* callback invocations */
    uint32_t tx_errors;     /* callback failures */
    uint32_t channel_switches; /* channel callback invocations that succeeded */
    uint32_t elapsed_ms;    /* run time shown, clamped to duration */
    uint32_t remaining_ms;  /* duration - elapsed_ms */
    uint32_t rng;           /* BEACON_RANDOM state */
    uint8_t channel_index;  /* index into cfg.channels */
    uint8_t current_channel; /* channel in use for the next frame */
    uint8_t ssid_index;     /* next SSID entry for the list modes */
    uint32_t frame_index;   /* frames built so far (variant sequencing, AKN-0024) */
    bool channel_applied;   /* the first channel callback has succeeded */
} flood_ctrl_t;

/* Zero the controller into IDLE. */
void flood_ctrl_init(flood_ctrl_t *c);

/* Validate cfg and arm a run: IDLE or STOPPED -> CONFIRMED, counters zeroed.
 * AKN_ERR_INVALID_ARG for a NULL pointer or an invalid configuration (bad
 * mode, channels outside 1..14, empty/count overflow, bounds outside, SSID
 * longer than 32, list mode without SSIDs); AKN_ERR_STATE while already
 * CONFIRMED or RUNNING. */
akn_err_t flood_ctrl_confirm(flood_ctrl_t *c, const flood_cfg_t *cfg);

/* CONFIRMED -> RUNNING at now_us. The first frame is due on the first tick
 * at or after now_us. AKN_ERR_STATE unless CONFIRMED. */
akn_err_t flood_ctrl_start(flood_ctrl_t *c, uint64_t now_us);

/*
 * Advance the controller to now_us: apply the initial channel, hop when the
 * dwell elapsed, and when a frame is due build it into a local buffer and
 * pass it to tx(ctx, frame, len). At most one frame is sent per tick; after
 * a send the next due time is now + interval. Returns AKN_OK while running
 * or when the deadline ends the run; the failing callback's error when the
 * channel or TX callback fails (state STOPPED, reason ERROR); AKN_ERR_STATE
 * when not RUNNING; AKN_ERR_INVALID_ARG for NULL pointers or a timestamp
 * before started_us.
 */
akn_err_t flood_ctrl_tick(flood_ctrl_t *c, uint64_t now_us, flood_tx_fn tx,
                          flood_channel_fn channel, void *ctx);

/*
 * Stop at now_us with reason (FLOOD_STOP_NONE is treated as USER). RUNNING
 * -> STOPPED with the counters updated to now_us; CONFIRMED -> IDLE with no
 * frame ever sent. Returns true when the state changed, false otherwise.
 */
bool flood_ctrl_stop(flood_ctrl_t *c, uint64_t now_us, flood_stop_reason_t reason);

/* flood_ctrl_stop(..., FLOOD_STOP_USER). */
bool flood_ctrl_stop_user(flood_ctrl_t *c, uint64_t now_us);

/* Back to IDLE with counters and configuration cleared. */
void flood_ctrl_reset(flood_ctrl_t *c);

/* Pure xorshift32 step; a NULL state returns 0 and a zero state is replaced
 * by FLOOD_RNG_DEFAULT_SEED so the generator never locks at zero. */
uint32_t flood_rng_next(uint32_t *state);

/*
 * Fill out[0..n-1] with a generated SSID of length FLOOD_RANDOM_SSID_MIN_LEN
 * .. FLOOD_RANDOM_SSID_MAX_LEN drawn from FLOOD_SSID_ALPHABET and return n
 * (0 for NULL out/rng).
 */
uint8_t flood_random_ssid(uint32_t *rng, uint8_t out[FLOOD_SSID_MAX]);

/* Static labels, never NULL: "idle"/"confirmed"/"running"/"stopped",
 * "none"/"done"/"user"/"error"/"timeout", and the mode names
 * "beacon_fixed"/"beacon_random"/"probe_wildcard"/"probe_list" plus the
 * AKN-0024 variants "beacon_rsn_look"/"beacon_hidden"/"beacon_utf8"/"probe_mix". */
const char *flood_state_str(flood_state_t state);
const char *flood_stop_reason_str(flood_stop_reason_t reason);
const char *flood_mode_str(flood_mode_t mode);
