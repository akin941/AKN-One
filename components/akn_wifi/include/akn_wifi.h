/*
 * akn_wifi.h — L3 Wi-Fi analysis service (TASKS.md AKN-1005, ADR-0027,
 * ADR-0028; AKN-0004, ADR-0052): brings the ESP32-S3's own Wi-Fi up in
 * promiscuous receive on demand and pumps full frames through the pure cores
 * (dot11_frame, survey, capture_core, history_core, wifi_svc).
 *
 * Receive-first: the service and its transport expose no transmit path at all
 * (ADR-0027 §3, ADR-0049). The radio is opened lazily — `akn_wifi_start()` from
 * the analysis app, never at boot (ADR-0028) — so the emulator never runs the
 * unmodelled RF path and production scenes boot unchanged. State changes are
 * published as AKN_EVT_SYSTEM / AKN_SYS_WIFI with system.arg =
 * AKN_WIFI_EVT_MODULE.
 *
 * While running, the service hops channels (1..14, AKN_WIFI_HOP_MS dwell) and
 * keeps the bounded per-channel RSSI/frame-count history and the fixed ring of
 * full captured frames. Consumers read the ring in place through
 * akn_wifi_capture_visit() — no copy through the UI task.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "akn_err.h"
#include "capture_core.h"
#include "history_core.h"
#include "survey.h"

#define AKN_SYS_WIFI        10u

#define AKN_WIFI_EVT_MODULE 1 /* akn_wifi_ready() changed */

/* Start the dormant service task (core 0, below the UI). The radio stays down
 * until akn_wifi_start(); never fails the boot. Call after akn_event_init(). */
akn_err_t akn_wifi_init(void);

/*
 * Bring the radio up in promiscuous receive and begin folding frames into the
 * survey, the full-frame ring and the channel/RSSI history. AKN_OK when it is
 * receiving; an error, radio left down, if the SoC's Wi-Fi does not
 * initialise. Idempotent while running.
 */
akn_err_t akn_wifi_start(void);

/* Bring the radio down and stop receiving. Safe whether or not started. */
void akn_wifi_stop(void);

/* True while the radio is up and receiving. Any task. */
bool akn_wifi_ready(void);

/*
 * Pin the running receiver to one 2.4 GHz channel (1..14) for targeted
 * capture (AKN-0009); 0 resumes the channel-hop schedule. Safe from any task.
 */
void akn_wifi_pin_channel(uint8_t channel);

/* Copy a consistent snapshot of the survey for a reader (the app). out must be
 * non-NULL; zeros it when the service has no data yet. */
void akn_wifi_survey_copy(wifi_survey_t *out);

/* Copy a consistent snapshot of the capture summaries ring (the summaries the
 * detail view and the survey file show, AKN-1008). out must be non-NULL. */
void akn_wifi_capture_copy(wifi_capture_t *out);

/* Copy a consistent snapshot of the channel-hop / per-channel RSSI history
 * (AKN-0004). out must be non-NULL. */
void akn_wifi_history_copy(wifi_history_t *out);

/*
 * Visit the full-frame capture ring oldest first, passing each record's pointer
 * in place (no copy through the UI task) to fn. Stops when fn returns false.
 * Returns how many frames were visited. fn must be non-NULL. The service lock
 * is held while fn runs, so fn must not block for long or call akn_wifi_*.
 */
uint32_t akn_wifi_capture_visit(wifi_capture_visit_fn fn, void *ctx);
