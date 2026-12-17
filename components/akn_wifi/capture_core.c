/*
 * capture_core.c — full-frame capture records and ring (TASKS.md AKN-0004,
 * ADR-0052). Pure, fixed storage, no allocation, no frame parsing: the ring
 * holds raw frames for the parser and the PCAP writer to consume in place.
 */
#include "capture_core.h"

#include <string.h>

_Static_assert(WIFI_CAPTURE_FRAME_MAX == 2346u, "documented 802.11 frame maximum");
_Static_assert(WIFI_CAPTURE_FRAME_RING * sizeof(wifi_capture_frame_t) <=
                   WIFI_CAPTURE_RING_BUDGET_BYTES,
               "capture ring exceeds ADR-0052's memory budget");

void capture_ring_init(wifi_capture_ring_t *r)
{
    if (r != NULL) {
        memset(r, 0, sizeof(*r));
    }
}

akn_err_t capture_frame_set(wifi_capture_frame_t *f, const uint8_t *data, size_t len,
                            size_t wire_len, int8_t rssi, uint8_t channel, uint64_t timestamp_us,
                            bool truncated)
{
    if (f == NULL || data == NULL || len == 0u || len > WIFI_CAPTURE_FRAME_MAX || wire_len < len ||
        wire_len > 0xFFFFu) {
        return AKN_ERR_INVALID_ARG;
    }
    f->timestamp_us = timestamp_us;
    f->len = (uint16_t)len;
    f->wire_len = (uint16_t)wire_len;
    f->rssi = rssi;
    f->channel = channel;
    f->truncated = truncated || wire_len > len;
    memcpy(f->data, data, len);
    return AKN_OK;
}

static bool frame_valid(const wifi_capture_frame_t *f)
{
    return f != NULL && f->len > 0u && f->len <= WIFI_CAPTURE_FRAME_MAX && f->wire_len >= f->len;
}

akn_err_t capture_ring_push(wifi_capture_ring_t *r, const wifi_capture_frame_t *f)
{
    if (r == NULL || !frame_valid(f)) {
        return AKN_ERR_INVALID_ARG;
    }
    r->rec[r->head] = *f;
    r->head = (r->head + 1u) % WIFI_CAPTURE_FRAME_RING;
    r->count++;
    return AKN_OK;
}

akn_err_t capture_ring_push_raw(wifi_capture_ring_t *r, const uint8_t *data, size_t len,
                                size_t wire_len, int8_t rssi, uint8_t channel,
                                uint64_t timestamp_us, bool truncated)
{
    if (r == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = capture_frame_set(&r->rec[r->head], data, len, wire_len, rssi, channel,
                                      timestamp_us, truncated);
    if (err != AKN_OK) {
        return err; /* slot and counters untouched */
    }
    r->head = (r->head + 1u) % WIFI_CAPTURE_FRAME_RING;
    r->count++;
    return AKN_OK;
}

uint32_t capture_ring_len(const wifi_capture_ring_t *r)
{
    if (r == NULL) {
        return 0u;
    }
    return (r->count < WIFI_CAPTURE_FRAME_RING) ? r->count : WIFI_CAPTURE_FRAME_RING;
}

const wifi_capture_frame_t *capture_ring_at(const wifi_capture_ring_t *r, uint32_t index)
{
    uint32_t n = capture_ring_len(r);
    if (r == NULL || index >= n) {
        return NULL;
    }
    uint32_t first = (r->count < WIFI_CAPTURE_FRAME_RING) ? 0u : r->head;
    return &r->rec[(first + index) % WIFI_CAPTURE_FRAME_RING];
}

const wifi_capture_frame_t *capture_ring_newest(const wifi_capture_ring_t *r)
{
    uint32_t n = capture_ring_len(r);
    if (n == 0u) {
        return NULL;
    }
    return capture_ring_at(r, n - 1u);
}

uint32_t capture_ring_visit(const wifi_capture_ring_t *r, wifi_capture_visit_fn fn, void *ctx)
{
    if (r == NULL || fn == NULL) {
        return 0u;
    }
    uint32_t n = capture_ring_len(r);
    for (uint32_t i = 0; i < n; i++) {
        const wifi_capture_frame_t *f = capture_ring_at(r, i);
        if (f == NULL) {
            return i;
        }
        if (!fn(f, ctx)) {
            return i + 1u; /* the stopping frame was visited too */
        }
    }
    return n;
}
