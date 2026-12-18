/*
 * akn_wps_air_port.h — ESP-IDF port for the pure WPS on-air engine
 * (TASKS.md AKN-0028, ADR-0081). Target-only: the implementation owns the
 * radio (unassociated WIFI_MODE_STA, RAM storage, no esp_wifi_connect/config,
 * promiscuous RX on one channel, raw 802.11 TX with >= 100 ms spacing) and
 * drives the AKN-0027 wps_pin scanner across bounded attempts of the pure
 * wps_air_core state machine. Nothing runs at boot; open/start are explicit
 * and close/stop always leave the radio stopped and deinitialised.
 *
 * Logs (if any) carry state/counters only; PIN, SSID, PSK and key material
 * are never logged. The successful result is returned only through
 * akn_wps_air_port_status() after a FOUND terminal state.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "akn_err.h"
#include "wps_air_core.h"
#include "wps_pin.h"

#define AKN_WPS_AIR_CHANNEL_MIN 1u
#define AKN_WPS_AIR_CHANNEL_MAX 14u

typedef struct {
    uint8_t ssid[32];
    uint8_t ssid_len;
    wps_scan_cfg_t scan_cfg;      /* zero fields select the wps_pin defaults */
    bool include_m7_settings;     /* include SSID/auth/encr/key in M7 plain */
} akn_wps_air_port_cfg_t;

typedef enum {
    AKN_WPS_AIR_PORT_IDLE = 0,
    AKN_WPS_AIR_PORT_RUNNING,
    AKN_WPS_AIR_PORT_FOUND,
    AKN_WPS_AIR_PORT_EXHAUSTED,
    AKN_WPS_AIR_PORT_LOCKED,
    AKN_WPS_AIR_PORT_STOPPED,
    AKN_WPS_AIR_PORT_ERROR,
} akn_wps_air_port_state_t;

typedef struct {
    akn_wps_air_port_state_t state;
    wps_scan_state_t scan_state;
    wps_scan_phase_t phase;
    wps_scan_stop_reason_t stop_reason;
    bool ap_locked; /* AP setup locked / AP lockout latch */
    bool radio_open;
    uint32_t attempted;
    uint32_t sent;
    uint32_t tx_frames;
    uint32_t tx_errors;
    uint32_t rx_frames;
    uint32_t rx_bad;
    uint64_t elapsed_ms;
    /* Live single-attempt stage and last-attempt outcome (status screen). */
    wps_air_state_t stage;
    wps_air_outcome_t last_outcome;
    wps_air_fail_reason_t last_reason;
    uint32_t candidate_index; /* next index inside the active scan phase */
    uint32_t first_half;      /* 0..9999 after HALF_FOUND (else 0) */
    uint8_t consecutive_failures;
    uint8_t lockout_count;
    uint32_t retry_after_ms;  /* BACKOFF remaining or LOCKED policy backoff */
    bool have_result; /* true only after FOUND; fields below copy the result */
    char pin[WPS_PIN_LEN + 1u];
    char ssid[33];
    char psk[65];
    uint16_t auth_type;
    uint16_t encr_type;
} akn_wps_air_port_status_t;

/*
 * Open the radio lazily on `channel` (1..14) targeting `bssid`: default event
 * loop, esp_wifi_init with RAM storage, unassociated WIFI_MODE_STA (never
 * connects or writes station config), start, promiscuous MGMT|DATA filter and
 * receive callback, tune channel, promiscuous on. Idempotent when open
 * (retunes and updates the target BSSID). AKN_ERR_INVALID_ARG for bad
 * channel/BSSID, AKN_ERR_IO when the radio does not come up (left down).
 */
akn_err_t akn_wps_air_port_open(const uint8_t bssid[WPS_MAC_LEN], uint8_t channel);

/* Stop any running scan and leave promiscuous, stop and deinitialise the
 * radio. Safe whether or not open. */
void akn_wps_air_port_close(void);

/*
 * Start an explicitly confirmed scan against the opened target. Requires the
 * radio to be open. Fills default scanner bounds when cfg->scan_cfg is all
 * zero and validates them. AKN_ERR_STATE while open/radio closed or a scan is
 * already RUNNING; AKN_ERR_INVALID_ARG for bad cfg/SSID/scan bounds.
 */
akn_err_t akn_wps_air_port_start(const akn_wps_air_port_cfg_t *cfg);

/*
 * Start a single explicit 8-digit PIN attempt (the "Single PIN" UI mode)
 * against the opened target. The PIN must pass the WPS checksum
 * (wps_pin_validate()); it is run as a full M1-M8 attempt and the port
 * observes the scanner backoff/lockout policy for the retry-after view.
 * Same state/argument rules as akn_wps_air_port_start(). The PIN is wiped
 * on stop/close/terminal state and never logged.
 */
akn_err_t akn_wps_air_port_start_single(const akn_wps_air_port_cfg_t *cfg, const char *pin);

/*
 * Request stop from any state. When not inside a step, marks STOPPED and
 * closes the radio immediately; during a step the attempt loop stops at once,
 * finishes STOPPED and closes the radio before the step returns.
 */
void akn_wps_air_port_stop(void);

/*
 * Drive one bounded scanner step from the caller's task: when the wps_pin
 * scanner is ready for a candidate, runs exactly one on-air attempt (<= 5 s,
 * TX spacing >= 100 ms, stop-aware) and feeds the result back into wps_pin
 * (NACK -> failure/backoff/lockout, AP lockout -> locked, half-found ->
 * second phase, success -> FOUND). Returns true while the scan is RUNNING
 * (including backoff waiting); false on any terminal state (FOUND,
 * EXHAUSTED, LOCKED, STOPPED, ERROR, IDLE).
 */
bool akn_wps_air_port_step(void);

/* Snapshot state/counters and (only after FOUND) PIN/SSID/PSK. NULL ignored. */
void akn_wps_air_port_status(akn_wps_air_port_status_t *out);
