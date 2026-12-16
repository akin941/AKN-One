/*
 * dot11_mgmt.c — 802.11 management-frame construction (stark_wifi_attack.h).
 * Pure: no ESP-IDF header, host-tested against spec-derived vectors. Real
 * addressed-frame layout: dst[0..5], src[6..11], addr3/bssid[12..17], duration
 * [18..19], frame control [20..21], then the kind body. Builds deauth,
 * disassociation and probe request/response frames for one shot on the radio;
 * transmission is the port's job, not this core's.
 */
#include "stark_wifi_attack.h"

/* Supported-rates IE tail: element value 0x82 (11 Mbps only) on DS channel 6. */
#define DOT11_SUP_RATES_LEN   4u /* one length byte + four rate octets */
#define DOT11_DS_PARAMS_LEN   2u /* one length byte + one channel octet */

size_t dot11_mgmt_build(dot11_mgmt_kind_t kind, const dot11_mac_t *dst,
                        const dot11_mac_t *src, const dot11_mac_t *bssid,
                        uint8_t info, const char *ssid, uint8_t *out, size_t cap)
{
    for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
        out[i] = dst ? dst->a[i] : 0u;
        out[DOT11_ADDR_LEN + i] = src ? src->a[i] : 0u;
    }

    if (kind == DOT11_MGMT_DEAUTH || kind == DOT11_MGMT_DISASSOC ||
        kind == DOT11_MGMT_ASSOC_REQ || kind == DOT11_MGMT_ASSOC_RESP) {
        /* Reason/status code occupies the two octets after the fixed header. */
        if (cap < DOT11_FIXED + 2u) {
            return 0;
        }
        for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
            out[2 * DOT11_ADDR_LEN + i] = bssid ? bssid->a[i] : DOT11_BROADCAST;
        }
        out[DOT11_FIXED - 4u] = 0x00; /* duration */
        out[DOT11_FIXED - 3u] = 0x00; /* duration */
        out[DOT11_FIXED - 2u] = (uint8_t)((kind & 0xFu) << 4); /* FC octet 0: mgmt + subtype */
        out[DOT11_FIXED - 1u] = 0x00; /* To DS = From DS = retry = protected = 0 */
        out[DOT11_FIXED]     = (uint8_t)(info & 0xFFu);          /* reason/status code */
        out[DOT11_FIXED + 1u] = 0x00;                             /* second reason octet */
        return DOT11_FIXED + 2u;
    }

    if (kind == DOT11_MGMT_PROBE_REQ || kind == DOT11_MGMT_PROBE_RESP) {
        size_t n = 0u;
        const char *ssid_base = ssid; /* counting advances the local pointer */
        if (ssid) {
            while (*ssid && n < DOT11_SSID_MAX) {
                n++;
                ssid++;
            }
        }
        if (n > DOT11_SSID_MAX) {
            return 0;
        }
        for (size_t i = 0; i < DOT11_ADDR_LEN; i++) {
            out[2 * DOT11_ADDR_LEN + i] = bssid ? bssid->a[i] : 0u; /* BSSID */
        }
        out[DOT11_FIXED - 4u] = 0x00; /* duration */
        out[DOT11_FIXED - 3u] = 0x00; /* duration */
        out[DOT11_FIXED - 2u] = (uint8_t)((kind & 0xFu) << 4); /* FC octet 0: mgmt + subtype */
        out[DOT11_FIXED - 1u] = 0x00; /* To DS = From DS = retry = protected = 0 */
        size_t p = DOT11_FIXED;      /* index of the first information element */
        if (ssid_base) {
            out[p++] = (uint8_t)(1 + n); /* SSID element length */
            for (size_t i = 0; i < n; i++) {
                out[p++] = (uint8_t)ssid_base[i];
            }
        } else {
            out[p++] = 0x00;               /* empty wildcard SSID element */
        }
        out[p++] = 0x01;             /* supported-rates element tag */
        for (size_t i = 0; i < DOT11_SUP_RATES_LEN; i++) {
            out[p++] = (uint8_t)(i < 4 ? (0x82u + i) : 0x96u);
        }
        out[p++] = 0x03;             /* DS parameters element tag */
        out[p++] = 0x06;             /* channel 6 */
        size_t len = p;
        if (len > DOT11_FRAME_MAX || cap < len) {
            return 0;
        }
        return len;
    }

    return STARK_ERR_NOT_SUPPORTED;
}
