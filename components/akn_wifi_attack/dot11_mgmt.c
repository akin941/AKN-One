/*
 * dot11_mgmt.c — 802.11 management-frame construction (akn_wifi_attack.h).
 * Pure: no ESP-IDF header, host-tested against spec-derived vectors.
 *
 * Layout per IEEE 802.11 (non-HT management, 24-octet header):
 *   FC[0..1] duration[2..3] addr1[4..9] addr2[10..15] addr3[16..21] seq[22..23]
 * followed by the body: a two-octet reason/status code for deauth, disassoc
 * and association, a 12-octet fixed-parameter block + information elements
 * for a beacon, or an information-element list for probe request/response.
 * All bounds are checked before any byte is written.
 */
#include "akn_wifi_attack.h"

/* Supported Rates element value: 1, 2, 5.5 and 11 Mbps basic rates. */
static const uint8_t k_rates[DOT11_RATES_LEN] = {0x82u, 0x84u, 0x8Bu, 0x96u};

/* DS Parameter Set default for the legacy probe builder (channel 6). */
#define DOT11_DS_CHANNEL 0x06u

static void put_addr(uint8_t *p, const dot11_mac_t *m, uint8_t fallback)
{
    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        p[i] = m ? m->a[i] : fallback;
    }
}

static void put_fc(uint8_t *p, dot11_mgmt_kind_t kind)
{
    unsigned sub = (unsigned)kind & 0xFu;
    p[0] = (uint8_t)(DOT11_FC_TYPE_MGMT | (sub << 4));
    p[1] = 0x00u; /* To DS = From DS = retry = protected = 0 */
}

static void put_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)((v >> 8) & 0xFFu);
}

static void put_le64(uint8_t *p, uint64_t v)
{
    for (size_t i = 0; i < 8u; i++) {
        p[i] = (uint8_t)((v >> (8u * i)) & 0xFFu);
    }
}

/* Write SSID, Supported Rates and DS Parameter Set elements; returns the new offset. */
static size_t put_tail(uint8_t *out, size_t p, const uint8_t *ssid, uint8_t ssid_len,
                       uint8_t channel)
{
    out[p++] = DOT11_IE_ID_SSID;
    out[p++] = ssid_len;
    for (size_t i = 0; i < ssid_len; i++) {
        out[p++] = ssid[i];
    }
    out[p++] = DOT11_IE_ID_RATES;
    out[p++] = (uint8_t)DOT11_RATES_LEN;
    for (size_t i = 0; i < DOT11_RATES_LEN; i++) {
        out[p++] = k_rates[i];
    }
    out[p++] = DOT11_IE_ID_DS;
    out[p++] = (uint8_t)DOT11_DS_LEN;
    out[p++] = channel;
    return p;
}

size_t dot11_mgmt_build(dot11_mgmt_kind_t kind, const dot11_mac_t *dst,
                        const dot11_mac_t *src, const dot11_mac_t *bssid,
                        uint8_t info, const char *ssid, uint8_t *out, size_t cap)
{
    if (out == NULL) {
        return 0u;
    }

    const bool has_code = (kind == DOT11_MGMT_DEAUTH || kind == DOT11_MGMT_DISASSOC ||
                           kind == DOT11_MGMT_ASSOC_REQ || kind == DOT11_MGMT_ASSOC_RESP);
    const bool is_probe = (kind == DOT11_MGMT_PROBE_REQ || kind == DOT11_MGMT_PROBE_RESP);
    if (!has_code && !is_probe) {
        return (size_t)AKN_ERR_NOT_SUPPORTED;
    }

    size_t total = DOT11_HDR_LEN + (has_code ? DOT11_BODY_CODE_LEN : 0u);
    size_t ssid_len = 0u;
    if (is_probe) {
        if (ssid != NULL) {
            while (ssid[ssid_len] != '\0' && ssid_len <= DOT11_SSID_MAX) {
                ssid_len++;
            }
            if (ssid_len > DOT11_SSID_MAX) {
                return 0u; /* SSID longer than 32 octets */
            }
        }
        total += DOT11_IE_HDR_LEN + ssid_len;
        total += DOT11_IE_HDR_LEN + DOT11_RATES_LEN;
        total += DOT11_IE_HDR_LEN + DOT11_DS_LEN;
    }
    if (cap < total) {
        return 0u;
    }

    put_fc(&out[DOT11_OFF_FC], kind);
    out[DOT11_OFF_DURATION] = 0x00u;
    out[DOT11_OFF_DURATION + 1u] = 0x00u;
    put_addr(&out[DOT11_OFF_ADDR1], dst, DOT11_BROADCAST);
    put_addr(&out[DOT11_OFF_ADDR2], src, 0x00u);
    put_addr(&out[DOT11_OFF_ADDR3], bssid, DOT11_BROADCAST);
    out[DOT11_OFF_SEQ] = 0x00u;
    out[DOT11_OFF_SEQ + 1u] = 0x00u;

    size_t p = DOT11_HDR_LEN;
    if (has_code) {
        out[p++] = info;  /* reason/status code, little-endian */
        out[p++] = 0x00u;
    } else {
        p = put_tail(out, p, (const uint8_t *)ssid, (uint8_t)ssid_len, DOT11_DS_CHANNEL);
    }
    return p;
}

size_t dot11_beacon_build(const dot11_mac_t *bssid, const uint8_t *ssid, uint8_t ssid_len,
                          uint8_t channel, uint16_t beacon_interval, uint16_t capability,
                          uint64_t timestamp, uint8_t *out, size_t cap)
{
    if (out == NULL || bssid == NULL || (ssid == NULL && ssid_len > 0u) ||
        ssid_len > DOT11_SSID_MAX || channel < 1u || channel > 14u || beacon_interval == 0u) {
        return 0u;
    }
    size_t total = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + DOT11_IE_HDR_LEN + ssid_len +
                   DOT11_IE_HDR_LEN + DOT11_RATES_LEN + DOT11_IE_HDR_LEN + DOT11_DS_LEN;
    if (cap < total) {
        return 0u;
    }

    put_fc(&out[DOT11_OFF_FC], DOT11_MGMT_BEACON);
    out[DOT11_OFF_DURATION] = 0x00u;
    out[DOT11_OFF_DURATION + 1u] = 0x00u;
    put_addr(&out[DOT11_OFF_ADDR1], NULL, DOT11_BROADCAST);
    put_addr(&out[DOT11_OFF_ADDR2], bssid, 0x00u);
    put_addr(&out[DOT11_OFF_ADDR3], bssid, 0x00u);
    out[DOT11_OFF_SEQ] = 0x00u;
    out[DOT11_OFF_SEQ + 1u] = 0x00u;

    size_t p = DOT11_HDR_LEN;
    put_le64(&out[p], timestamp);
    p += 8u;
    put_le16(&out[p], beacon_interval);
    p += 2u;
    put_le16(&out[p], capability);
    p += 2u;
    return put_tail(out, p, ssid, ssid_len, channel);
}

size_t dot11_probe_build(const dot11_mac_t *src, const uint8_t *ssid, uint8_t ssid_len,
                         uint8_t channel, uint8_t *out, size_t cap)
{
    if (out == NULL || src == NULL || (ssid == NULL && ssid_len > 0u) ||
        ssid_len > DOT11_SSID_MAX || channel < 1u || channel > 14u) {
        return 0u;
    }
    size_t total = DOT11_HDR_LEN + DOT11_IE_HDR_LEN + ssid_len + DOT11_IE_HDR_LEN +
                   DOT11_RATES_LEN + DOT11_IE_HDR_LEN + DOT11_DS_LEN;
    if (cap < total) {
        return 0u;
    }

    put_fc(&out[DOT11_OFF_FC], DOT11_MGMT_PROBE_REQ);
    out[DOT11_OFF_DURATION] = 0x00u;
    out[DOT11_OFF_DURATION + 1u] = 0x00u;
    put_addr(&out[DOT11_OFF_ADDR1], NULL, DOT11_BROADCAST);
    put_addr(&out[DOT11_OFF_ADDR2], src, 0x00u);
    put_addr(&out[DOT11_OFF_ADDR3], NULL, DOT11_BROADCAST);
    out[DOT11_OFF_SEQ] = 0x00u;
    out[DOT11_OFF_SEQ + 1u] = 0x00u;
    return put_tail(out, DOT11_HDR_LEN, ssid, ssid_len, channel);
}
