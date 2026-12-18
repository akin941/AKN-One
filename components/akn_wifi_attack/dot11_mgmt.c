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

/* Extended Supported Rates for the mixed probe variant (12, 18, 24, 36 Mbps). */
static const uint8_t k_ext_rates[DOT11_EXT_RATES_LEN] = {0x0Cu, 0x12u, 0x18u, 0x24u};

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

size_t dot11_ie_append(uint8_t *out, size_t off, size_t cap, uint8_t id, const uint8_t *data,
                       uint8_t len)
{
    if (out == NULL || (data == NULL && len > 0u) || off > cap) {
        return 0u;
    }
    size_t need = (size_t)len + 2u;
    if (cap - off < need) {
        return 0u;
    }
    out[off] = id;
    out[off + 1u] = len;
    for (size_t i = 0u; i < (size_t)len; i++) {
        out[off + 2u + i] = data[i];
    }
    return off + need;
}

/* Write the common beacon header and 12-octet fixed parameters; returns 36. */
static size_t put_beacon_prefix(uint8_t *out, const dot11_mac_t *bssid, uint16_t beacon_interval,
                                uint16_t capability, uint64_t timestamp)
{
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
    return p;
}

size_t dot11_beacon_build_hidden(const dot11_mac_t *bssid, uint8_t channel,
                                 uint16_t beacon_interval, uint16_t capability,
                                 uint64_t timestamp, uint8_t *out, size_t cap)
{
    if (out == NULL || bssid == NULL || channel < 1u || channel > 14u || beacon_interval == 0u) {
        return 0u;
    }
    size_t total = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + DOT11_IE_HDR_LEN +
                   DOT11_IE_HDR_LEN + DOT11_RATES_LEN + DOT11_IE_HDR_LEN + DOT11_DS_LEN;
    if (cap < total) {
        return 0u;
    }
    size_t p = put_beacon_prefix(out, bssid, beacon_interval, capability, timestamp);
    return put_tail(out, p, NULL, 0u, channel);
}

/* Append the 20-octet RSN IE body for a look-only WPA2-CCMP or WPA3-SAE frame. */
static size_t append_rsn_look(uint8_t *out, size_t p, size_t cap, dot11_rsn_look_t look)
{
    uint8_t ie[DOT11_RSN_IE_LEN];
    size_t n = 0u;
    ie[n++] = 0x01u; /* version 1, little-endian */
    ie[n++] = 0x00u;
    ie[n++] = DOT11_RSN_OUI_0; /* group cipher suite: CCMP-128 */
    ie[n++] = DOT11_RSN_OUI_1;
    ie[n++] = DOT11_RSN_OUI_2;
    ie[n++] = DOT11_RSN_CIPHER_CCMP;
    ie[n++] = 0x01u; /* pairwise cipher suite count = 1 */
    ie[n++] = 0x00u;
    ie[n++] = DOT11_RSN_OUI_0; /* pairwise: CCMP-128 */
    ie[n++] = DOT11_RSN_OUI_1;
    ie[n++] = DOT11_RSN_OUI_2;
    ie[n++] = DOT11_RSN_CIPHER_CCMP;
    ie[n++] = 0x01u; /* AKM suite count = 1 */
    ie[n++] = 0x00u;
    ie[n++] = DOT11_RSN_OUI_0;
    ie[n++] = DOT11_RSN_OUI_1;
    ie[n++] = DOT11_RSN_OUI_2;
    ie[n++] = (uint8_t)(look == DOT11_RSN_LOOK_WPA3_SAE ? DOT11_RSN_AKM_SAE : DOT11_RSN_AKM_PSK);
    ie[n++] = 0x00u; /* RSN capabilities = 0 */
    ie[n++] = 0x00u;
    return dot11_ie_append(out, p, cap, DOT11_IE_ID_RSN, ie, (uint8_t)sizeof ie);
}

size_t dot11_beacon_build_rsn_look(const dot11_mac_t *bssid, const uint8_t *ssid,
                                   uint8_t ssid_len, uint8_t channel, uint16_t beacon_interval,
                                   uint64_t timestamp, dot11_rsn_look_t look, uint8_t *out,
                                   size_t cap)
{
    if (out == NULL || bssid == NULL || (ssid == NULL && ssid_len > 0u) ||
        ssid_len > DOT11_SSID_MAX || channel < 1u || channel > 14u || beacon_interval == 0u ||
        (look != DOT11_RSN_LOOK_WPA2_CCMP && look != DOT11_RSN_LOOK_WPA3_SAE)) {
        return 0u;
    }
    size_t total = DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + DOT11_IE_HDR_LEN + ssid_len +
                   DOT11_IE_HDR_LEN + DOT11_RATES_LEN + DOT11_IE_HDR_LEN + DOT11_DS_LEN +
                   DOT11_IE_HDR_LEN + DOT11_RSN_IE_LEN;
    if (cap < total) {
        return 0u;
    }
    size_t p = put_beacon_prefix(out, bssid, beacon_interval,
                                 (uint16_t)(DOT11_CAP_ESS | DOT11_CAP_PRIVACY), timestamp);
    p = put_tail(out, p, ssid, ssid_len, channel);
    return append_rsn_look(out, p, cap, look);
}

size_t dot11_probe_build_mixed(const dot11_mac_t *src, const dot11_ssid_t *ssids, size_t count,
                               size_t variant, uint8_t channel, uint8_t *out, size_t cap)
{
    if (out == NULL || src == NULL || (ssids == NULL && count > 0u) || channel < 1u ||
        channel > 14u) {
        return 0u;
    }
    const uint8_t *ssid = NULL;
    uint8_t ssid_len = 0u;
    if (count > 0u && (variant % (count + 1u)) != count) {
        const dot11_ssid_t *sel = &ssids[variant % (count + 1u)];
        if (sel->len > DOT11_SSID_MAX) {
            return 0u;
        }
        ssid = sel->data;
        ssid_len = sel->len;
    }
    size_t total = DOT11_HDR_LEN + DOT11_IE_HDR_LEN + ssid_len + DOT11_IE_HDR_LEN +
                   DOT11_RATES_LEN + DOT11_IE_HDR_LEN + DOT11_EXT_RATES_LEN + DOT11_IE_HDR_LEN +
                   DOT11_DS_LEN;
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

    size_t p = DOT11_HDR_LEN;
    p = dot11_ie_append(out, p, cap, DOT11_IE_ID_SSID, ssid, ssid_len);
    if (p == 0u) {
        return 0u;
    }
    p = dot11_ie_append(out, p, cap, DOT11_IE_ID_RATES, k_rates, DOT11_RATES_LEN);
    if (p == 0u) {
        return 0u;
    }
    p = dot11_ie_append(out, p, cap, DOT11_IE_ID_EXT_RATES, k_ext_rates, DOT11_EXT_RATES_LEN);
    if (p == 0u) {
        return 0u;
    }
    p = dot11_ie_append(out, p, cap, DOT11_IE_ID_DS, &channel, DOT11_DS_LEN);
    return p;
}
