/*
 * akn_ble.h — L3 BLE analysis service (TASKS.md AKN-1006, ADR-0027/0029,
 * ADR-0028): brings the ESP32-S3's own BLE up as a passive observer on demand
 * and folds advertising reports through the pure cores (ble_adv, ble_svc).
 *
 * Receive-first: the service and its transport expose no advertise/transmit
 * path at all (ADR-0027 §3). The controller is brought up lazily —
 * `akn_ble_start()` from the analysis app, never at boot (ADR-0028). State
 * changes publish AKN_EVT_SYSTEM / AKN_SYS_BLE with system.arg =
 * AKN_BLE_EVT_MODULE.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "ble_svc.h"
#include "akn_err.h"

#define AKN_SYS_BLE        11u

#define AKN_BLE_EVT_MODULE 1 /* akn_ble_ready() changed */

/* Start the dormant service task (core 0, below the UI). The controller stays
 * down until akn_ble_start(); never fails the boot. Call after akn_event_init(). */
akn_err_t akn_ble_init(void);

/*
 * Bring the BLE controller up and begin a passive observer scan, folding
 * advertising reports into the device list. AKN_OK when scanning; an error,
 * controller left down, if BLE does not initialise. Idempotent while running.
 */
akn_err_t akn_ble_start(void);

/* Bring the controller down and stop scanning. Safe whether or not started. */
void akn_ble_stop(void);

/* True while the observer scan is running. Any task. */
bool akn_ble_ready(void);

/* Copy a consistent snapshot of the device list for a reader (the app). out
 * must be non-NULL; zeros it when the service has no data yet. */
void akn_ble_devices_copy(ble_svc_t *out);
