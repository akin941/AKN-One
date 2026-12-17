/*
 * capture_core.h — full-frame 802.11 capture records and the bounded frame ring
 * (TASKS.md AKN-0004, ADR-0052): the layout handed from the transport through
 * the service to the frame parser and the PCAP writer, and the fixed-size ring
 * that holds complete frames for consumers without copying them through the UI
 * task. Pure: no ESP-IDF, no I/O, no allocation.
 *
 * A record carries the captured bytes with their length, the frame's on-air
 * length, RSSI, channel, capture timestamp and a truncation flag. A frame cut
 * short (wire_len > len, or the caller flagged it) keeps the flag set and is
 * never handed to dot11_parse. Fixed storage; the compile-time budget check in
 * capture_core.c keeps the ring inside ADR-0052's memory budget.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/*
 * Documented maximum 802.11 frame captured: 2346 octets (the commonly cited
 * maximum MPDU length — a 2304-octet MSDU plus MAC header, LLC/SNAP and FCS).
 * Frames longer than this are stored truncated with `truncated` set.
 */
#define WIFI_CAPTURE_FRAME_MAX         2346u
/* Full frames kept in the bounded ring, oldest overwritten. */
#define WIFI_CAPTURE_FRAME_RING        8u
/* Fixed memory budget for the ring (20 KiB); checked at compile time. */
#define WIFI_CAPTURE_RING_BUDGET_BYTES (WIFI_CAPTURE_FRAME_RING * 2560u)

/* One captured 802.11 frame: metadata followed by the raw octets. */
typedef struct {
    uint64_t timestamp_us; /* capture time, monotonic microseconds */
    uint16_t len;          /* captured octets in data (1..MAX) */
    uint16_t wire_len;     /* frame length on air, incl. FCS */
    int8_t rssi;           /* dBm */
    uint8_t channel;       /* 2.4 GHz channel 1..14 */
    bool truncated;        /* capture incomplete (wire_len > len) */
    uint8_t data[WIFI_CAPTURE_FRAME_MAX];
} wifi_capture_frame_t;

/* Bounded ring of full capture records. */
typedef struct {
    wifi_capture_frame_t rec[WIFI_CAPTURE_FRAME_RING];
    uint32_t head;  /* next write slot */
    uint32_t count; /* total frames ever pushed */
} wifi_capture_ring_t;

/* Zero a ring. */
void capture_ring_init(wifi_capture_ring_t *r);

/*
 * Fill f from a captured buffer: copies data[0..len), records len, wire_len,
 * rssi, channel, timestamp_us and `truncated`. `truncated` is forced true when
 * wire_len > len, so the flag always reflects a cut capture. AKN_ERR_INVALID_ARG
 * (f unchanged) for NULL pointers, len 0, len > WIFI_CAPTURE_FRAME_MAX,
 * wire_len < len, or wire_len > 65535.
 */
akn_err_t capture_frame_set(wifi_capture_frame_t *f, const uint8_t *data, size_t len,
                            size_t wire_len, int8_t rssi, uint8_t channel, uint64_t timestamp_us,
                            bool truncated);

/* Push a prepared record, overwriting the oldest slot when full. */
akn_err_t capture_ring_push(wifi_capture_ring_t *r, const wifi_capture_frame_t *f);

/*
 * Push one frame built straight from a captured buffer without a large temporary
 * record on the caller's stack. Same validation as capture_frame_set; on error
 * the ring is unchanged.
 */
akn_err_t capture_ring_push_raw(wifi_capture_ring_t *r, const uint8_t *data, size_t len,
                                size_t wire_len, int8_t rssi, uint8_t channel,
                                uint64_t timestamp_us, bool truncated);

/* Frames currently held (0..WIFI_CAPTURE_FRAME_RING). */
uint32_t capture_ring_len(const wifi_capture_ring_t *r);

/* Held frame at oldest-first index (0 = oldest), or NULL out of range. */
const wifi_capture_frame_t *capture_ring_at(const wifi_capture_ring_t *r, uint32_t index);

/* Newest held frame, or NULL when the ring is empty. */
const wifi_capture_frame_t *capture_ring_newest(const wifi_capture_ring_t *r);

/* Visitor over held frames, oldest first; returning false stops the walk. */
typedef bool (*wifi_capture_visit_fn)(const wifi_capture_frame_t *f, void *ctx);

/*
 * Feed every held frame's pointer to fn, oldest first, without copying. Stops
 * when fn returns false. Returns how many frames were visited. r and fn must be
 * non-NULL (NULL returns 0). The pointers stay valid until the next push.
 */
uint32_t capture_ring_visit(const wifi_capture_ring_t *r, wifi_capture_visit_fn fn, void *ctx);
