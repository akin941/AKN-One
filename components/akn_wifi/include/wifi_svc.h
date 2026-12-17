/*
 * wifi_svc.h — the pure Wi-Fi analysis step (TASKS.md AKN-1004, ADR-0027;
 * AKN-0004, ADR-0052): fold one received 802.11 frame into the survey, the
 * capture summaries, the full-frame capture ring and the channel/RSSI history.
 * This is the host-testable heart of the service; akn_wifi.c (target) only
 * pumps the transport into it on the service task. No ESP-IDF, no I/O.
 *
 * A truncated capture is stored in the full-frame ring with its flag set and is
 * never handed to dot11_parse; a complete frame is parsed once and feeds both
 * the parser and the capture ring.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "capture_core.h"
#include "history_core.h"
#include "survey.h"

/* Fixed state budget for the pure service (capture ring + history + survey with
 * its AP detail/security table; AKN-0005 raised the 24 KiB budget of ADR-0052). */
#define WIFI_SVC_BUDGET_BYTES (32u * 1024u)

typedef struct {
    wifi_survey_t survey;
    wifi_capture_t capture;     /* 64 summaries (log/detail view) */
    wifi_capture_ring_t frames; /* 8 full frames (AKN-0004, parser/PCAP) */
    wifi_history_t history;     /* channel hop + per-channel RSSI/frame history */
    uint32_t truncated_frames;  /* captures flagged truncated (never parsed) */
    uint8_t pinned_channel;     /* 0 = hop schedule, 1..14 = fixed channel (AKN-0009) */
} wifi_svc_t;

/* Zero the survey, summary ring, full-frame ring, history and counters. */
void wifi_svc_init(wifi_svc_t *s);

/* Set the channel dwell used by the history schedule (microseconds, > 0). */
void wifi_svc_set_dwell(wifi_svc_t *s, uint32_t dwell_us);

/*
 * Pin the service to one channel (1..14) for targeted capture (AKN-0009);
 * 0 (or out of range) resumes the deterministic hop schedule. While pinned,
 * wifi_svc_advance() reports the pinned channel without advancing history.
 */
void wifi_svc_pin_channel(wifi_svc_t *s, uint8_t channel);

/*
 * Advance the channel-hop schedule to now_us. When the channel changed, returns
 * true and writes the new 1..14 channel to *channel (when non-NULL) so the port
 * can retune the radio; the survey's current channel follows the hop.
 */
bool wifi_svc_advance(wifi_svc_t *s, uint64_t now_us, uint8_t *channel);

/*
 * Dissect one complete frame (buf[0..len), received at `rssi` on `channel` 1..14
 * with timestamp_us) and fold it into the survey, capture summaries, full-frame
 * ring and history. A frame that does not dissect, or a channel out of 1..14, is
 * dropped without touching the aggregates and returns AKN_ERR_INVALID_ARG;
 * AKN_OK when it was counted. Never stores credential material (SECURITY_SCOPE
 * §2); the full-frame ring holds the raw capture for the parser/PCAP path.
 * s and buf must be non-NULL. Kept for the existing summary path; uses
 * timestamp 0 and wire_len == len.
 */
akn_err_t wifi_svc_on_frame(wifi_svc_t *s, const uint8_t *buf, size_t len, int8_t rssi,
                            uint8_t channel);

/*
 * Full receive step (AKN-0004). `len` is the number of captured octets in
 * buf[0..len); `wire_len` is the on-air frame length (>= len); `truncated` is
 * the transport's capture-truncation flag. A capture is treated as truncated
 * when `truncated` is true or wire_len > len: it is stored in the full-frame
 * ring with `truncated` set, counted in history and truncated_frames, and is
 * NEVER parsed or folded into the survey/capture summaries. A complete frame is
 * parsed by dot11_parse and feeds the survey, summary ring and full-frame ring.
 * Returns AKN_OK when the frame was captured (complete or flagged truncated);
 * AKN_ERR_INVALID_ARG for NULL pointers, len 0, len > WIFI_CAPTURE_FRAME_MAX,
 * wire_len < len or an out-of-range channel, changing nothing.
 */
akn_err_t wifi_svc_on_rx(wifi_svc_t *s, const uint8_t *buf, size_t len, size_t wire_len,
                         int8_t rssi, uint8_t channel, uint64_t timestamp_us, bool truncated);
