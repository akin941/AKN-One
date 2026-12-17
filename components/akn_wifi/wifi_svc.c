/*
 * wifi_svc.c — the pure Wi-Fi analysis step (AKN-1004, ADR-0027; AKN-0004,
 * ADR-0052). Dissect a received frame and fold it into the survey, the capture
 * summaries, the full-frame capture ring and the channel/RSSI history. Pure;
 * built from the AKN-1001/1003/0004 cores. No credential material is retained
 * as parsed fields (SECURITY_SCOPE §2); the full-frame ring keeps raw captures
 * for the parser/PCAP path.
 */
#include "wifi_svc.h"

#include <string.h>

#include "dot11_frame.h"

_Static_assert(sizeof(wifi_svc_t) <= WIFI_SVC_BUDGET_BYTES,
               "wifi_svc state exceeds ADR-0052's memory budget");

void wifi_svc_init(wifi_svc_t *s)
{
    if (s != NULL) {
        survey_init(&s->survey);
        capture_init(&s->capture);
        capture_ring_init(&s->frames);
        wifi_history_init(&s->history, 1u, WIFI_HISTORY_DWELL_US);
        s->truncated_frames = 0u;
        s->pinned_channel = 0u;
    }
}

void wifi_svc_set_dwell(wifi_svc_t *s, uint32_t dwell_us)
{
    if (s != NULL) {
        wifi_history_set_dwell(&s->history, dwell_us);
    }
}

void wifi_svc_pin_channel(wifi_svc_t *s, uint8_t channel)
{
    if (s == NULL) {
        return;
    }
    s->pinned_channel = (channel >= 1u && channel <= WIFI_SURVEY_CHANNELS) ? channel : 0u;
}

bool wifi_svc_advance(wifi_svc_t *s, uint64_t now_us, uint8_t *channel)
{
    if (s == NULL) {
        return false;
    }
    if (s->pinned_channel >= 1u && s->pinned_channel <= WIFI_SURVEY_CHANNELS) {
        survey_set_channel(&s->survey, s->pinned_channel);
        if (channel != NULL) {
            *channel = s->pinned_channel;
        }
        return false;
    }
    bool changed = wifi_history_advance(&s->history, now_us);
    uint8_t ch = wifi_history_channel(&s->history);
    if (ch >= 1u && ch <= WIFI_SURVEY_CHANNELS) {
        survey_set_channel(&s->survey, ch);
    }
    if (channel != NULL) {
        *channel = ch;
    }
    return changed;
}

akn_err_t wifi_svc_on_rx(wifi_svc_t *s, const uint8_t *buf, size_t len, size_t wire_len,
                         int8_t rssi, uint8_t channel, uint64_t timestamp_us, bool truncated)
{
    if (s == NULL || buf == NULL || len == 0u || len > WIFI_CAPTURE_FRAME_MAX || channel < 1u ||
        channel > WIFI_SURVEY_CHANNELS || wire_len < len || wire_len > 0xFFFFu) {
        return AKN_ERR_INVALID_ARG;
    }
    bool cut = truncated || wire_len > len;
    if (cut) {
        /* Flagged, stored for the capture path, and never parsed. */
        akn_err_t err = capture_ring_push_raw(&s->frames, buf, len, wire_len, rssi, channel,
                                              timestamp_us, true);
        if (err != AKN_OK) {
            return err;
        }
        wifi_history_on_frame(&s->history, timestamp_us, rssi);
        s->truncated_frames++;
        return AKN_OK;
    }

    dot11_frame_t f;
    if (dot11_parse(buf, len, &f) != AKN_OK) {
        return AKN_ERR_INVALID_ARG; /* malformed frame: drop, change nothing */
    }
    akn_err_t err =
        capture_ring_push_raw(&s->frames, buf, len, wire_len, rssi, channel, timestamp_us, false);
    if (err != AKN_OK) {
        return err;
    }
    wifi_history_on_frame(&s->history, timestamp_us, rssi);

    /* The radio's channel is the ground truth for where this frame was heard;
     * survey_add still prefers a beacon's own DS channel when it carries one. */
    survey_set_channel(&s->survey, channel);
    err = survey_add_at(&s->survey, &f, rssi, timestamp_us);
    if (err != AKN_OK) {
        return err;
    }

    wifi_capture_rec_t r;
    memset(&r, 0, sizeof r);
    r.channel = channel;
    r.type = (uint8_t)f.type;
    r.subtype = f.subtype;
    r.rssi = rssi;
    r.seq = f.has_seq ? f.seq : 0u;
    if (f.addr3 != NULL) {
        memcpy(r.bssid, f.addr3, 6);
    }
    capture_push(&s->capture, &r);
    return AKN_OK;
}

akn_err_t wifi_svc_on_frame(wifi_svc_t *s, const uint8_t *buf, size_t len, int8_t rssi,
                            uint8_t channel)
{
    return wifi_svc_on_rx(s, buf, len, len, rssi, channel, 0u, false);
}
