/*
 * history_core.h — deterministic channel hopping and bounded channel/RSSI
 * history (TASKS.md AKN-0004, ADR-0052): a pure 2.4 GHz scan schedule (channels
 * 1..14, fixed dwell) and a ring of completed dwell windows, each holding the
 * channel, frame count and RSSI min/max/last for that window. Timestamps are
 * supplied by the caller (the port reads esp_timer; host tests feed a fake
 * clock), so every transition is deterministic and host-testable.
 *
 * Pure: no ESP-IDF, no I/O, no allocation. Fixed storage; the compile-time
 * check in history_core.c keeps the state inside the documented budget.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define WIFI_HISTORY_CHANNELS     14u          /* 2.4 GHz channels 1..14 */
#define WIFI_HISTORY_RING         32u          /* completed dwell windows kept */
#define WIFI_HISTORY_DWELL_US     250000u      /* default dwell (250 ms) */
#define WIFI_HISTORY_BUDGET_BYTES (2u * 1024u) /* fixed state budget (2 KiB) */

/* One completed channel dwell window. rssi_* valid only when frames > 0. */
typedef struct {
    uint64_t timestamp_us; /* window start, monotonic microseconds */
    uint8_t channel;       /* 1..14 */
    uint32_t frames;       /* frames heard during the window */
    int8_t rssi_min;
    int8_t rssi_max;
    int8_t rssi_last;
} wifi_history_entry_t;

typedef struct {
    uint64_t dwell_us;        /* window length, > 0 */
    uint64_t window_start_us; /* start of the open window */
    uint8_t channel;          /* channel of the open window, 1..14 */
    uint32_t frames;          /* open-window counters (same shape as entry) */
    int8_t rssi_min;
    int8_t rssi_max;
    int8_t rssi_last;
    wifi_history_entry_t ring[WIFI_HISTORY_RING]; /* completed windows */
    uint32_t head;                                /* next ring write slot */
    uint32_t count;                               /* total completed windows pushed (saturating) */
} wifi_history_t;

/*
 * Zero h and start on first_channel (clamped to 1..14) with dwell_us (0 uses
 * WIFI_HISTORY_DWELL_US). The first window starts at timestamp 0.
 */
void wifi_history_init(wifi_history_t *h, uint8_t first_channel, uint32_t dwell_us);

/* Change the dwell length for subsequent windows (ignored when dwell_us == 0). */
void wifi_history_set_dwell(wifi_history_t *h, uint32_t dwell_us);

/*
 * Advance the scan schedule to now_us: every dwell window that has elapsed is
 * closed and pushed into the bounded ring (empty windows included, oldest
 * overwritten), the channel advances modulo 14, and the open window resets.
 * A now_us before the window start changes nothing. Returns true when the
 * current channel changed (a caller should retune the radio).
 */
bool wifi_history_advance(wifi_history_t *h, uint64_t now_us);

/* Current scan channel (1..14), or 0 for NULL. */
uint8_t wifi_history_channel(const wifi_history_t *h);

/*
 * Account one frame heard at now_us: advances the schedule first, then folds
 * the RSSI into the open window (frame count and min/max/last).
 */
void wifi_history_on_frame(wifi_history_t *h, uint64_t now_us, int8_t rssi);

/* Number of completed windows held (0..WIFI_HISTORY_RING). */
uint32_t wifi_history_len(const wifi_history_t *h);

/* Held window at oldest-first index (0 = oldest), or NULL out of range. */
const wifi_history_entry_t *wifi_history_at(const wifi_history_t *h, uint32_t index);

/* Copy the open (not yet completed) window's fields into *out. */
void wifi_history_current(const wifi_history_t *h, wifi_history_entry_t *out);
