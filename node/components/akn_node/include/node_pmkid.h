/*
 * node_pmkid.h — passive PMKID / 4-way handshake capture on the ESP32-C3
 * helper node (AKN-0032, ADR-0079). Passive only: software-deauth/trigger TX
 * is never sent from this module. PMKID_START prepares promiscuous RX on the
 * control channel, the command loop sends ACK(PMKID_START) and the next tick
 * tunes to the capture channel; found findings are emitted as PMKID_RESULT
 * fragments (<= 16 stored), and the capture ends on duration expiry or
 * PMKID_STOP with PMKID_DONE before the control channel is restored.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"
#include "node_proto.h"

/* Reset capture state (no radio call, no transmission). Call once at boot. */
void node_pmkid_init(void);

/*
 * Prepare a passive capture: validate bounds, remember the control channel,
 * start promiscuous RX on the current (control) channel and arm the state
 * machine. The caller sends ACK(PMKID_START) after this returns AKN_OK; the
 * radio is tuned to the capture channel on the next node_pmkid_tick().
 * AKN_ERR_BUSY when a capture is already active, AKN_ERR_INVALID_ARG for bad
 * bounds, AKN_ERR_IO when the radio/promiscuous mode cannot start.
 */
akn_err_t node_pmkid_start(const node_pmkid_start_t *req, uint16_t seq, uint8_t node_id,
                           uint64_t now_us);

/*
 * Stop an active capture now and send PMKID_DONE (reason STOPPED) with the
 * supplied sequence, then restore the control channel. Returns false when no
 * capture is active.
 */
bool node_pmkid_stop(uint64_t now_us, uint16_t seq);

/* Drain queued 802.11 frames, process EAPOL/beacons, enforce the duration. */
void node_pmkid_tick(uint64_t now_us);

/* True while a capture owns the radio (from prepare through PMKID_DONE). */
bool node_pmkid_active(void);
