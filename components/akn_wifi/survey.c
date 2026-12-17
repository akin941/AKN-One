/*
 * survey.c — Wi-Fi channel/RSSI survey and capture ring (AKN-1003, ADR-0027).
 * Pure, fixed storage, no allocation after init. Summaries only — no frame
 * body, no credential material (SECURITY_SCOPE §2).
 */
#include "survey.h"

#include <stdio.h>
#include <string.h>

void survey_init(wifi_survey_t *s)
{
    if (s != NULL) {
        memset(s, 0, sizeof(*s));
    }
}

void survey_set_channel(wifi_survey_t *s, uint8_t channel)
{
    if (s != NULL && channel >= 1u && channel <= WIFI_SURVEY_CHANNELS) {
        s->cur_channel = channel;
    }
}

/* Record the frame's BSSID (addr3) in the bounded distinct table if it is new. */
static void survey_track_bssid(wifi_survey_t *s, const uint8_t *bssid)
{
    for (uint16_t i = 0; i < s->bssid_count; i++) {
        if (memcmp(s->bssids[i], bssid, 6) == 0) {
            return;
        }
    }
    if (s->bssid_count < WIFI_SURVEY_MAX_BSSIDS) {
        memcpy(s->bssids[s->bssid_count], bssid, 6);
        s->bssid_count++;
    }
}

static wifi_ap_t *survey_find_or_add_ap(wifi_survey_t *s, const uint8_t *bssid)
{
    for (uint16_t i = 0; i < s->ap_count; i++) {
        if (memcmp(s->aps[i].bssid, bssid, 6) == 0) {
            return &s->aps[i];
        }
    }
    if (s->ap_count >= WIFI_SURVEY_MAX_AP) {
        return NULL; /* bounded: once full, a new BSSID is not stored */
    }
    wifi_ap_t *ap = &s->aps[s->ap_count++];
    memset(ap, 0, sizeof(*ap));
    memcpy(ap->bssid, bssid, 6);
    ap->band = (uint8_t)WIFI_BAND_24GHZ;
    ap->phy = (uint8_t)WIFI_PHY_UNKNOWN;
    return ap;
}

static wifi_ap_t *survey_lookup_ap(wifi_survey_t *s, const uint8_t *bssid)
{
    for (uint16_t i = 0; i < s->ap_count; i++) {
        if (memcmp(s->aps[i].bssid, bssid, 6) == 0) {
            return &s->aps[i];
        }
    }
    return NULL;
}

static bool survey_client_unicast(const uint8_t *mac)
{
    if (mac == NULL || (mac[0] & 0x01u) != 0u) {
        return false; /* broadcast or multicast is not a client address */
    }
    for (size_t i = 0; i < 6; i++) {
        if (mac[i] != 0u) {
            return true;
        }
    }
    return false;
}

/* Remember one client MAC for an AP; bounded, no duplicates, the AP's own
 * BSSID and group/zero addresses are ignored. */
static void survey_note_client(wifi_ap_t *ap, const uint8_t *client)
{
    if (ap == NULL || !survey_client_unicast(client) || memcmp(ap->bssid, client, 6) == 0) {
        return;
    }
    for (uint8_t i = 0; i < ap->client_count; i++) {
        if (memcmp(ap->clients[i], client, 6) == 0) {
            return;
        }
    }
    if (ap->client_count < WIFI_AP_CLIENTS_MAX) {
        memcpy(ap->clients[ap->client_count], client, 6);
        ap->client_count++;
    }
}

/* Supported-rate octets (bit 7 = basic) whose rate is OFDM (6, 9, 12, 18, 24, 36, 48, 54 Mbps). */
static bool rates_have_ofdm(const uint8_t *rates, uint8_t len)
{
    static const uint8_t k_ofdm[] = {0x0C, 0x12, 0x18, 0x24, 0x30, 0x48, 0x60, 0x6C};
    for (uint8_t i = 0; i < len; i++) {
        uint8_t r = (uint8_t)(rates[i] & 0x7Fu);
        for (size_t j = 0; j < sizeof k_ofdm; j++) {
            if (r == k_ofdm[j]) {
                return true;
            }
        }
    }
    return false;
}

static wifi_phy_t survey_phy_of(const dot11_frame_t *f)
{
    const uint8_t *val = NULL;
    uint8_t val_len = 0u;
    if (f->ies != NULL && dot11_find_ie(f->ies, f->ies_len, DOT11_IE_HT_CAP, &val, &val_len)) {
        return WIFI_PHY_11N;
    }
    if (f->rates != NULL && f->rates_len > 0u) {
        return rates_have_ofdm(f->rates, f->rates_len) ? WIFI_PHY_11G : WIFI_PHY_11B;
    }
    return WIFI_PHY_UNKNOWN;
}

static void survey_update_ap(wifi_ap_t *ap, const dot11_frame_t *f, uint8_t ch, int8_t rssi,
                             uint64_t timestamp_us)
{
    if (ap->frames == 0u) {
        ap->rssi_min = rssi;
        ap->rssi_max = rssi;
    } else {
        if (rssi < ap->rssi_min) {
            ap->rssi_min = rssi;
        }
        if (rssi > ap->rssi_max) {
            ap->rssi_max = rssi;
        }
    }
    ap->rssi_last = rssi;
    ap->frames++;
    ap->channel = ch;
    ap->band = (uint8_t)WIFI_BAND_24GHZ;
    if (ap->frames == 1u) {
        ap->first_seen_us = timestamp_us;
    }
    ap->last_seen_us = timestamp_us;

    if (f->has_bss &&
        (f->subtype == DOT11_MGMT_BEACON || f->subtype == DOT11_MGMT_PROBE_RESP)) {
        if (f->ssid != NULL && f->ssid_len > 0u) {
            if (f->ssid_len <= WIFI_AP_SSID_MAX) {
                memcpy(ap->ssid, f->ssid, f->ssid_len);
                ap->ssid_len = f->ssid_len;
                ap->hidden = false;
            }
        } else if (ap->ssid_len == 0u) {
            ap->hidden = true;
        }
        ap->phy = (uint8_t)survey_phy_of(f);
        ap->has_aps_fields = true;
        if (sec_audit_from_frame(f, &ap->sec) == AKN_OK) {
            ap->sec_valid = true;
        }
    }
}

akn_err_t survey_add_at(wifi_survey_t *s, const dot11_frame_t *f, int8_t rssi,
                        uint64_t timestamp_us)
{
    if (s == NULL || f == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t ch = (f->has_channel && f->channel >= 1u && f->channel <= WIFI_SURVEY_CHANNELS)
                     ? f->channel
                     : s->cur_channel;
    if (ch < 1u || ch > WIFI_SURVEY_CHANNELS) {
        return AKN_ERR_INVALID_ARG; /* no resolvable channel: write nothing */
    }

    wifi_chan_stat_t *st = &s->chan[ch - 1u];
    if (st->frames == 0u) {
        st->rssi_min = rssi;
        st->rssi_max = rssi;
    } else {
        if (rssi < st->rssi_min) {
            st->rssi_min = rssi;
        }
        if (rssi > st->rssi_max) {
            st->rssi_max = rssi;
        }
    }
    st->rssi_last = rssi;
    st->frames++;

    if (f->addr3 != NULL) {
        survey_track_bssid(s, f->addr3);
        /* An AP table entry is for a unicast BSSID; group-addressed addr3
         * (e.g. a probe request's broadcast) is not an access point. */
        if ((f->addr3[0] & 0x01u) == 0u) {
            wifi_ap_t *ap = survey_find_or_add_ap(s, f->addr3);
            if (ap != NULL) {
                survey_update_ap(ap, f, ch, rssi, timestamp_us);
            }
            /* Client MACs paired with this AP (AKN-0006). */
            if (ap != NULL) {
                if (f->type == DOT11_TYPE_MGMT) {
                    if (f->addr1 != NULL && f->addr2 != NULL) {
                        if (memcmp(f->addr1, ap->bssid, 6) == 0) {
                            survey_note_client(ap, f->addr2);
                        } else if (memcmp(f->addr2, ap->bssid, 6) == 0) {
                            survey_note_client(ap, f->addr1);
                        }
                    }
                } else if (f->type == DOT11_TYPE_DATA) {
                    const uint8_t *ap_mac = NULL;
                    const uint8_t *client = NULL;
                    if (f->to_ds && !f->from_ds) {
                        ap_mac = f->addr1;
                        client = f->addr2;
                    } else if (!f->to_ds && f->from_ds) {
                        ap_mac = f->addr2;
                        client = f->addr1;
                    }
                    if (ap_mac != NULL && client != NULL) {
                        wifi_ap_t *data_ap = survey_lookup_ap(s, ap_mac);
                        survey_note_client(data_ap, client);
                    }
                }
            }
        }
    }
    return AKN_OK;
}

akn_err_t survey_add(wifi_survey_t *s, const dot11_frame_t *f, int8_t rssi)
{
    return survey_add_at(s, f, rssi, 0u);
}

size_t survey_ap_count(const wifi_survey_t *s)
{
    if (s == NULL) {
        return 0u;
    }
    return s->ap_count < WIFI_SURVEY_MAX_AP ? (size_t)s->ap_count : (size_t)WIFI_SURVEY_MAX_AP;
}

const wifi_ap_t *survey_ap_at(const wifi_survey_t *s, size_t index)
{
    if (s == NULL || index >= survey_ap_count(s)) {
        return NULL;
    }
    return &s->aps[index];
}

const wifi_ap_t *survey_find_ap(const wifi_survey_t *s, const uint8_t bssid[6])
{
    if (s == NULL || bssid == NULL) {
        return NULL;
    }
    size_t n = survey_ap_count(s);
    for (size_t i = 0; i < n; i++) {
        if (memcmp(s->aps[i].bssid, bssid, 6) == 0) {
            return &s->aps[i];
        }
    }
    return NULL;
}

const char *wifi_phy_str(wifi_phy_t phy)
{
    switch (phy) {
        case WIFI_PHY_11B:
            return "11b";
        case WIFI_PHY_11G:
            return "11g";
        case WIFI_PHY_11N:
            return "11n";
        case WIFI_PHY_UNKNOWN:
        default:
            return "unknown";
    }
}

void capture_init(wifi_capture_t *c)
{
    if (c != NULL) {
        memset(c, 0, sizeof(*c));
    }
}

void capture_push(wifi_capture_t *c, const wifi_capture_rec_t *r)
{
    if (c == NULL || r == NULL) {
        return;
    }
    c->rec[c->head] = *r;
    c->head = (c->head + 1u) % WIFI_CAPTURE_RING;
    c->count++;
}

uint32_t capture_len(const wifi_capture_t *c)
{
    if (c == NULL) {
        return 0u;
    }
    return (c->count < WIFI_CAPTURE_RING) ? c->count : WIFI_CAPTURE_RING;
}

const wifi_capture_rec_t *capture_latest(const wifi_capture_t *c, const uint8_t bssid[6])
{
    if (c == NULL || bssid == NULL) {
        return NULL;
    }
    uint32_t n = capture_len(c);
    for (uint32_t back = 1; back <= n; back++) {
        const wifi_capture_rec_t *r =
            &c->rec[(c->head + WIFI_CAPTURE_RING - back) % WIFI_CAPTURE_RING];
        if (memcmp(r->bssid, bssid, 6) == 0) {
            return r;
        }
    }
    return NULL;
}

akn_err_t capture_format(const wifi_capture_rec_t *r, char *out, size_t n)
{
    if (r == NULL || out == NULL || n < WIFI_CAPTURE_LINE) {
        return AKN_ERR_INVALID_ARG;
    }
    int len = snprintf(out, n, "ch=%u t=%u/%u rssi=%d bssid=%02x:%02x:%02x:%02x:%02x:%02x seq=%u",
                       r->channel, r->type, r->subtype, r->rssi, r->bssid[0], r->bssid[1],
                       r->bssid[2], r->bssid[3], r->bssid[4], r->bssid[5], r->seq);
    if (len < 0 || (size_t)len >= n) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}
