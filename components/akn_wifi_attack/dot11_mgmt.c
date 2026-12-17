/*
 * dot11_mgmt.c — 802.11 management-frame construction (akn_wifi_attack.h).
 * Pure: no ESP-IDF header, host-tested against spec-derived vectors.
 *
 * Layout per IEEE 802.11 (non-HT management, 24-octet header):
 *   FC[0..1] duration[2..3] addr1[4..9] addr2[10..15] addr3[16..21] seq[22..23]
 * followed by the body: a two-octet reason/status code for deauth, disassoc
 * and association, or an information-element list for probe request/response.
 * All bounds are checked before any byte is written.
 */
#include "akn_wifi_attack.h"

/* Supported Rates element value: 1, 2, 5.5 and 11 Mbps basic rates. */
static const uint8_t k_rates[DOT11_RATES_LEN] = {0x82u, 0x84u, 0x8Bu, 0x96u};

/* DS Parameter Set: current channel (channel 6). */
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
        out[p++] = DOT11_IE_ID_SSID;
        out[p++] = (uint8_t)ssid_len;
        for (size_t i = 0; i < ssid_len; i++) {
            out[p++] = (uint8_t)ssid[i];
        }
        out[p++] = DOT11_IE_ID_RATES;
        out[p++] = (uint8_t)DOT11_RATES_LEN;
        for (size_t i = 0; i < DOT11_RATES_LEN; i++) {
            out[p++] = k_rates[i];
        }
        out[p++] = DOT11_IE_ID_DS;
        out[p++] = (uint8_t)DOT11_DS_LEN;
        out[p++] = DOT11_DS_CHANNEL;
    }
    return p;
}
