/*
 * stark_ble_transport.h — the ESP32-S3's own BLE as a passive observer
 * (TASKS.md STARK-1006, ADR-0027/0029): the only NimBLE caller. It brings the
 * controller and host up on demand, starts a passive scan, and hands received
 * advertising reports (address, RSSI, AD payload) to the caller. The controller
 * is brought up lazily by the service on app entry, never at boot (ADR-0028);
 * the emulator test image substitutes this component with a fake.
 *
 * Receive-first by construction: there is NO advertise, connect, or transmit
 * call here, and none is reachable through it (ADR-0027 §3). NimBLE is built
 * observer-role only (ADR-0029). One caller at a time: the stark_ble service.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "stark_err.h"

/* AD payload bytes kept per report: a legacy advertisement is at most 31. */
#define STARK_BLE_AD_MAX 31u

/*
 * Start a passive observer scan (no connection, no advertising, no transmit).
 * The controller/host are brought up once on the first call and then left up for
 * the session (ADR-0029: an observer has no teardown worth the cost, and NimBLE's
 * deinit pulls in the security manager an observer-only build omits); later calls
 * just (re)start the scan. STARK_OK once scanning is requested; an error if BLE
 * does not initialise. Idempotent while scanning.
 */
stark_err_t stark_ble_transport_open(void);

/* Cancel the scan (no more reports). The controller/host stay initialised for a
 * later open. Safe whether or not scanning. */
void stark_ble_transport_close(void);

/*
 * Take one advertising report. On a report: copies up to cap bytes of its AD
 * payload into ad_buf (its length, 0..cap, into *ad_len), the 6-byte advertiser
 * address into addr_out, and the address type and RSSI (dBm) through the out
 * pointers, and returns true. Returns false when none arrived within timeout_ms
 * or the transport is closed (the out params are untouched). A true with
 * *ad_len == 0 is a real report that carried no AD payload — distinct from the
 * false of a timeout. All out pointers must be non-NULL.
 */
bool stark_ble_transport_rx(uint8_t *ad_buf, size_t cap, size_t *ad_len, uint8_t addr_out[6],
                            uint8_t *addr_type, int8_t *rssi, uint32_t timeout_ms);
