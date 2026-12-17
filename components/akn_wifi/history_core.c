/*
 * history_core.c — channel-hop schedule and bounded channel/RSSI history
 * (TASKS.md AKN-0004, ADR-0052). Pure and deterministic: every transition is a
 * function of the caller's microsecond timestamp, with no clock read here.
 */
#include "history_core.h"

#include <string.h>

_Static_assert(sizeof(wifi_history_t) <= WIFI_HISTORY_BUDGET_BYTES,
               "channel history exceeds ADR-0052's memory budget");

void wifi_history_init(wifi_history_t *h, uint8_t first_channel, uint32_t dwell_us)
{
    if (h == NULL) {
        return;
    }
    memset(h, 0, sizeof(*h));
    h->dwell_us = (dwell_us == 0u) ? (uint64_t)WIFI_HISTORY_DWELL_US : (uint64_t)dwell_us;
    h->channel =
        (first_channel >= 1u && first_channel <= WIFI_HISTORY_CHANNELS) ? first_channel : 1u;
}

void wifi_history_set_dwell(wifi_history_t *h, uint32_t dwell_us)
{
    if (h != NULL && dwell_us > 0u) {
        h->dwell_us = (uint64_t)dwell_us;
    }
}

static uint8_t channel_after(uint8_t channel, uint64_t hops)
{
    uint64_t base = (uint64_t)(channel - 1u);
    uint64_t next = (base + (hops % WIFI_HISTORY_CHANNELS)) % WIFI_HISTORY_CHANNELS;
    return (uint8_t)(next + 1u);
}

static uint64_t sat_add_u32(uint32_t base, uint64_t add)
{
    uint64_t sum = (uint64_t)base + add;
    return (sum > 0xFFFFFFFFu) ? 0xFFFFFFFFu : sum;
}

static void ring_push(wifi_history_t *h, const wifi_history_entry_t *e)
{
    h->ring[h->head] = *e;
    h->head = (h->head + 1u) % WIFI_HISTORY_RING;
    h->count = (uint32_t)sat_add_u32(h->count, 1u);
}

bool wifi_history_advance(wifi_history_t *h, uint64_t now_us)
{
    if (h == NULL || h->dwell_us == 0u || now_us < h->window_start_us) {
        return false;
    }
    uint64_t elapsed = now_us - h->window_start_us;
    uint64_t hops = elapsed / h->dwell_us;
    if (hops == 0u) {
        return false;
    }

    uint8_t old_channel = h->channel;
    uint64_t start = h->window_start_us;
    uint64_t dwell = h->dwell_us;

    if (hops < WIFI_HISTORY_RING) {
        uint64_t remaining = hops;
        bool first = true;
        while (remaining > 0u) {
            wifi_history_entry_t e;
            memset(&e, 0, sizeof(e));
            e.timestamp_us = start;
            e.channel = channel_after(old_channel, hops - remaining);
            if (first) {
                e.frames = h->frames;
                e.rssi_min = h->rssi_min;
                e.rssi_max = h->rssi_max;
                e.rssi_last = h->rssi_last;
                first = false;
            }
            ring_push(h, &e);
            start += dwell;
            remaining--;
        }
    } else {
        /* Bounded work for a large clock jump: only the last RING windows
         * survive in the ring anyway. Window k=0 is the open one (with its
         * frames when hops == RING); every later closed window is empty. */
        uint64_t first_kept = hops - WIFI_HISTORY_RING;
        for (uint32_t j = 0; j < WIFI_HISTORY_RING; j++) {
            uint64_t k = first_kept + (uint64_t)j;
            wifi_history_entry_t e;
            memset(&e, 0, sizeof(e));
            e.timestamp_us = start + k * dwell;
            e.channel = channel_after(old_channel, k);
            if (k == 0u) {
                e.frames = h->frames;
                e.rssi_min = h->rssi_min;
                e.rssi_max = h->rssi_max;
                e.rssi_last = h->rssi_last;
            }
            uint32_t slot = (h->head + (uint32_t)(k % WIFI_HISTORY_RING)) % WIFI_HISTORY_RING;
            h->ring[slot] = e;
        }
        h->head = (h->head + (uint32_t)(hops % WIFI_HISTORY_RING)) % WIFI_HISTORY_RING;
        h->count = (uint32_t)sat_add_u32(h->count, hops);
    }

    h->channel = channel_after(old_channel, hops);
    h->window_start_us = now_us - (elapsed % dwell);
    h->frames = 0u;
    h->rssi_min = 0;
    h->rssi_max = 0;
    h->rssi_last = 0;
    return h->channel != old_channel;
}

uint8_t wifi_history_channel(const wifi_history_t *h)
{
    return (h == NULL) ? 0u : h->channel;
}

void wifi_history_on_frame(wifi_history_t *h, uint64_t now_us, int8_t rssi)
{
    if (h == NULL) {
        return;
    }
    (void)wifi_history_advance(h, now_us);
    if (h->frames == 0u) {
        h->rssi_min = rssi;
        h->rssi_max = rssi;
    } else {
        if (rssi < h->rssi_min) {
            h->rssi_min = rssi;
        }
        if (rssi > h->rssi_max) {
            h->rssi_max = rssi;
        }
    }
    h->rssi_last = rssi;
    h->frames++;
}

uint32_t wifi_history_len(const wifi_history_t *h)
{
    if (h == NULL) {
        return 0u;
    }
    return (h->count < WIFI_HISTORY_RING) ? h->count : WIFI_HISTORY_RING;
}

const wifi_history_entry_t *wifi_history_at(const wifi_history_t *h, uint32_t index)
{
    uint32_t n = wifi_history_len(h);
    if (h == NULL || index >= n) {
        return NULL;
    }
    uint32_t first = (h->count < WIFI_HISTORY_RING) ? 0u : h->head;
    return &h->ring[(first + index) % WIFI_HISTORY_RING];
}

void wifi_history_current(const wifi_history_t *h, wifi_history_entry_t *out)
{
    if (h == NULL || out == NULL) {
        return;
    }
    out->timestamp_us = h->window_start_us;
    out->channel = h->channel;
    out->frames = h->frames;
    out->rssi_min = h->rssi_min;
    out->rssi_max = h->rssi_max;
    out->rssi_last = h->rssi_last;
}
