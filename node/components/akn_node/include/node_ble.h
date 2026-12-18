/*
 * node_ble.h — ESP32-C3 BLE second radio for the helper node (AKN-0031,
 * ADR-0078). Lazy NimBLE (observer + broadcaster only; no central/peripheral,
 * no connect): passive scan (1..5 s, up to 24 devices, raw advertising data)
 * and bounded non-connectable advertising spam driven by the shared pure
 * adv_build/ble_spam_ctrl cores (100..1000 ms interval, <= 60 s auto-stop).
 *
 * Single radio: Wi-Fi (node_radio/node_cmd deauth/beacon/scan) and BLE never
 * run at the same time; node_cmd answers the conflicting request with
 * NODE_ERR_BUSY (ERROR), and node_ble returns AKN_ERR_BUSY if called while
 * the other operation is active.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"
#include "node_proto.h"

/* Reset BLE state (no NimBLE init, no radio call). Call once at boot. */
void node_ble_init(void);

/*
 * Blocking passive scan (ble_gap_disc, passive=1) for duration_s (1..5) and
 * copy up to max devices (<= 24) of raw advertising records into out.
 * Returns AKN_ERR_BUSY while advertising, AKN_ERR_STATE when NimBLE cannot
 * come up, AKN_ERR_IO for a radio failure, AKN_ERR_INVALID_ARG for bad args.
 */
akn_err_t node_ble_scan(uint8_t duration_s, node_ble_device_t *out, size_t max, size_t *out_count);

/*
 * Start non-connectable advertising spam from a validated request (mode 1..5,
 * channel 0/37/38/39, interval 100..1000 ms, duration 5..60 s). The first
 * payload is started immediately; node_ble_adv_tick() rotates payloads and
 * stops the advertising at the clamped duration (<= 60 s) or when the
 * payload burst budget runs out, whichever comes first.
 * Returns AKN_ERR_BUSY if a run is already active or the arbiter rate/cooldown
 * refuses the start, AKN_ERR_INVALID_ARG for bad bounds, AKN_ERR_STATE when
 * NimBLE cannot come up, AKN_ERR_IO for a radio failure.
 */
akn_err_t node_ble_adv_start(const node_ble_adv_start_t *cfg, uint64_t now_us);

/* Stop advertising now (idempotent; releases the radio arbiter). */
void node_ble_adv_stop(uint64_t now_us);

/* Advance the advertising controller; call from the main loop timer tick. */
void node_ble_adv_tick(uint64_t now_us);

/* True while a node-initiated advertising run is still active. */
bool node_ble_adv_active(void);
