/*
 * akn_wifi.h — L3 Wi-Fi analysis service (TASKS.md AKN-1005, ADR-0027,
 * ADR-0028): brings the ESP32-S3's own Wi-Fi up in promiscuous receive on
 * demand and pumps frames through the pure cores (dot11_frame, survey, wifi_svc).
 *
 * Receive-first: the service and its transport expose no transmit path at all
 * (ADR-0027 §3). The radio is opened lazily — `akn_wifi_start()` from the
 * analysis app, never at boot (ADR-0028) — so the emulator never runs the
 * unmodelled RF path and production scenes boot unchanged. State changes are
 * published as AKN_EVT_SYSTEM / AKN_SYS_WIFI with system.arg =
 * AKN_WIFI_EVT_MODULE.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>
#include "akn_err.h"
#include "survey.h"

#define AKN_SYS_WIFI        10u

#define AKN_WIFI_EVT_MODULE 1 /* akn_wifi_ready() changed */

/* Start the dormant service task (core 0, below the UI). The radio stays down
 * until akn_wifi_start(); never fails the boot. Call after akn_event_init(). */
akn_err_t akn_wifi_init(void);

/*
 * Bring the radio up in promiscuous receive and begin folding frames into the
 * survey. AKN_OK when it is receiving; an error, radio left down, if the SoC's
 * Wi-Fi does not initialise. Idempotent while running.
 */
akn_err_t akn_wifi_start(void);

/* Bring the radio down and stop receiving. Safe whether or not started. */
void akn_wifi_stop(void);

/* True while the radio is up and receiving. Any task. */
bool akn_wifi_ready(void);

/* Copy a consistent snapshot of the survey for a reader (the app). out must be
 * non-NULL; zeros it when the service has no data yet. */
void akn_wifi_survey_copy(wifi_survey_t *out);

/* Copy a consistent snapshot of the capture ring (the summaries the detail view
 * and the survey file show, AKN-1008). out must be non-NULL. */
void akn_wifi_capture_copy(wifi_capture_t *out);
