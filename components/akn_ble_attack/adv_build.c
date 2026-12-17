/*
 * adv_build.c — pure Bluetooth LE legacy advertising payload builders
 * (TASKS.md AKN-0010 AC 1, ADR-0053). No ESP-IDF headers, no allocation:
 * every builder appends one AD structure into the caller's buffer and
 * refuses to overflow either cap or the 31-octet legacy payload bound.
 */
#include "akn_ble_attack.h"

#include <string.h>

/* Reserve one AD structure header (length + type) and validate the total. */
static size_t ad_reserve(uint8_t *buf, size_t off, size_t cap, size_t data_len, uint8_t type)
{
    if (buf == NULL || off > cap) {
        return 0u;
    }
    size_t len_octet = 1u + data_len; /* type octet + data */
    size_t total = 1u + len_octet;
    if (len_octet > 255u || total > AKN_BLE_ADV_MAX || total > cap - off) {
        return 0u;
    }
    buf[off] = (uint8_t)len_octet;
    buf[off + 1u] = type;
    return off + 2u;
}

size_t ble_adv_ad_flags(uint8_t *buf, size_t off, size_t cap, uint8_t flags)
{
    size_t pos = ad_reserve(buf, off, cap, 1u, BLE_AD_TYPE_FLAGS);
    if (pos == 0u) {
        return 0u;
    }
    buf[pos] = flags;
    return pos + 1u;
}

size_t ble_adv_ad_uuid16(uint8_t *buf, size_t off, size_t cap, const uint16_t *uuids, size_t count,
                         bool complete)
{
    if (uuids == NULL || count == 0u || count > (size_t)127u) {
        return 0u;
    }
    size_t type = complete ? BLE_AD_TYPE_UUID16_FULL : BLE_AD_TYPE_UUID16_PARTIAL;
    size_t pos = ad_reserve(buf, off, cap, count * 2u, (uint8_t)type);
    if (pos == 0u) {
        return 0u;
    }
    for (size_t i = 0; i < count; i++) {
        uint16_t u = uuids[i];
        buf[pos++] = (uint8_t)(u & 0xFFu);
        buf[pos++] = (uint8_t)((u >> 8) & 0xFFu);
    }
    return pos;
}

size_t ble_adv_ad_uuid128(uint8_t *buf, size_t off, size_t cap, const uint8_t *uuids, size_t count,
                          bool complete)
{
    if (uuids == NULL || count == 0u || count > (size_t)15u) {
        return 0u;
    }
    size_t type = complete ? BLE_AD_TYPE_UUID128_FULL : BLE_AD_TYPE_UUID128_PARTIAL;
    size_t pos = ad_reserve(buf, off, cap, count * 16u, (uint8_t)type);
    if (pos == 0u) {
        return 0u;
    }
    memcpy(buf + pos, uuids, count * 16u);
    return pos + count * 16u;
}

size_t ble_adv_ad_name(uint8_t *buf, size_t off, size_t cap, const char *name, size_t len,
                       bool complete)
{
    if ((name == NULL && len > 0u) || len > 254u) {
        return 0u;
    }
    uint8_t type = complete ? BLE_AD_TYPE_NAME_FULL : BLE_AD_TYPE_NAME_SHORT;
    size_t pos = ad_reserve(buf, off, cap, len, type);
    if (pos == 0u) {
        return 0u;
    }
    if (len > 0u) {
        memcpy(buf + pos, name, len);
    }
    return pos + len;
}

size_t ble_adv_ad_mfg(uint8_t *buf, size_t off, size_t cap, uint16_t company_id,
                      const uint8_t *data, size_t data_len)
{
    if (data == NULL && data_len > 0u) {
        return 0u;
    }
    size_t pos = ad_reserve(buf, off, cap, 2u + data_len, BLE_AD_TYPE_MFG_SPECIFIC);
    if (pos == 0u) {
        return 0u;
    }
    buf[pos++] = (uint8_t)(company_id & 0xFFu);
    buf[pos++] = (uint8_t)((company_id >> 8) & 0xFFu);
    if (data_len > 0u) {
        memcpy(buf + pos, data, data_len);
    }
    return pos + data_len;
}

size_t ble_adv_ad_service_data16(uint8_t *buf, size_t off, size_t cap, uint16_t uuid,
                                 const uint8_t *data, size_t data_len)
{
    if (data == NULL && data_len > 0u) {
        return 0u;
    }
    size_t pos = ad_reserve(buf, off, cap, 2u + data_len, BLE_AD_TYPE_SVC_DATA16);
    if (pos == 0u) {
        return 0u;
    }
    buf[pos++] = (uint8_t)(uuid & 0xFFu);
    buf[pos++] = (uint8_t)((uuid >> 8) & 0xFFu);
    if (data_len > 0u) {
        memcpy(buf + pos, data, data_len);
    }
    return pos + data_len;
}

size_t ble_adv_ad_ibeacon(uint8_t *buf, size_t off, size_t cap, const uint8_t uuid[16],
                          uint16_t major, uint16_t minor, int8_t tx_power)
{
    if (uuid == NULL) {
        return 0u;
    }
    const size_t data_len = 2u + 1u + 1u + 16u + 2u + 2u + 1u; /* company+type+len uuid maj min tx */
    size_t pos = ad_reserve(buf, off, cap, data_len, BLE_AD_TYPE_MFG_SPECIFIC);
    if (pos == 0u) {
        return 0u;
    }
    buf[pos++] = (uint8_t)(BLE_IBEACON_COMPANY_ID & 0xFFu);
    buf[pos++] = (uint8_t)((BLE_IBEACON_COMPANY_ID >> 8) & 0xFFu);
    buf[pos++] = BLE_IBEACON_TYPE;
    buf[pos++] = BLE_IBEACON_LEN;
    memcpy(buf + pos, uuid, 16u);
    pos += 16u;
    buf[pos++] = (uint8_t)((major >> 8) & 0xFFu);
    buf[pos++] = (uint8_t)(major & 0xFFu);
    buf[pos++] = (uint8_t)((minor >> 8) & 0xFFu);
    buf[pos++] = (uint8_t)(minor & 0xFFu);
    buf[pos++] = (uint8_t)tx_power;
    return pos;
}

/* Eddystone URL reserved expansion codes 0x00..0x13. */
typedef struct {
    const char *suffix;
    uint8_t code;
} eddy_expansion_t;

static const eddy_expansion_t k_eddy_exp[] = {
    {".org/", 0x00u},  {".edu/", 0x01u},  {".net/", 0x02u},  {".info/", 0x03u},
    {".biz/", 0x04u},  {".gov/", 0x05u},  {".com/", 0x06u},  {".co.uk/", 0x07u},
    {".co.jp/", 0x08u}, {".com.au/", 0x09u}, {".com.br", 0x0Au}, {".com.cn", 0x0Bu},
    {".cn", 0x0Cu},    {".de", 0x0Du},    {".es", 0x0Eu},    {".fr", 0x0Fu},
    {".in", 0x10u},    {".it", 0x11u},    {".jp", 0x12u},    {".nl", 0x13u},
};

static bool eddy_literal_allowed(unsigned char c)
{
    if ((c >= (unsigned char)'A' && c <= (unsigned char)'Z') ||
        (c >= (unsigned char)'a' && c <= (unsigned char)'z') ||
        (c >= (unsigned char)'0' && c <= (unsigned char)'9')) {
        return true;
    }
    switch (c) {
    case '-':
    case '_':
    case '~':
    case '.':
    case '/':
    case ':':
    case '?':
    case '#':
    case '&':
    case '=':
    case '+':
    case '$':
    case '%':
    case '@':
    case ',':
    case ';':
    case '!':
        return true;
    default:
        return false;
    }
}

/*
 * Encode a URL into the Eddystone URL alphabet into out (capacity cap);
 * returns the encoded length or 0 when unsupported or too long.
 */
static size_t eddy_url_encode(const char *url, uint8_t *out, size_t cap)
{
    if (url == NULL || out == NULL) {
        return 0u;
    }
    size_t in = 0u;
    uint8_t scheme;
    if (strncmp(url, "https://www.", 12u) == 0) {
        scheme = 0x01u;
        in = 12u;
    } else if (strncmp(url, "http://www.", 11u) == 0) {
        scheme = 0x00u;
        in = 11u;
    } else if (strncmp(url, "https://", 8u) == 0) {
        scheme = 0x03u;
        in = 8u;
    } else if (strncmp(url, "http://", 7u) == 0) {
        scheme = 0x02u;
        in = 7u;
    } else {
        return 0u;
    }
    if (cap < 1u) {
        return 0u;
    }
    size_t pos = 0u;
    out[pos++] = scheme;
    while (url[in] != '\0') {
        size_t matched = 0u;
        uint8_t code = 0u;
        size_t n_exp = sizeof k_eddy_exp / sizeof k_eddy_exp[0];
        for (size_t i = 0; i < n_exp; i++) {
            size_t sl = strlen(k_eddy_exp[i].suffix);
            if (sl > matched && strncmp(url + in, k_eddy_exp[i].suffix, sl) == 0) {
                matched = sl;
                code = k_eddy_exp[i].code;
            }
        }
        if (matched > 0u) {
            if (pos >= cap) {
                return 0u;
            }
            out[pos++] = code;
            in += matched;
            continue;
        }
        unsigned char c = (unsigned char)url[in];
        if (!eddy_literal_allowed(c)) {
            return 0u;
        }
        if (pos >= cap) {
            return 0u;
        }
        out[pos++] = (uint8_t)c;
        in++;
    }
    return pos;
}

size_t ble_adv_ad_eddystone_url(uint8_t *buf, size_t off, size_t cap, int8_t tx_power,
                                const char *url)
{
    uint8_t enc[AKN_BLE_ADV_MAX];
    size_t enc_len = eddy_url_encode(url, enc, sizeof enc);
    if (enc_len == 0u) {
        return 0u;
    }
    size_t data_len = 2u + 1u + 1u + enc_len; /* uuid + frame type + tx + url */
    size_t pos = ad_reserve(buf, off, cap, data_len, BLE_AD_TYPE_SVC_DATA16);
    if (pos == 0u) {
        return 0u;
    }
    buf[pos++] = (uint8_t)(BLE_EDDYSTONE_UUID & 0xFFu);
    buf[pos++] = (uint8_t)((BLE_EDDYSTONE_UUID >> 8) & 0xFFu);
    buf[pos++] = BLE_EDDYSTONE_FRAME_URL;
    buf[pos++] = (uint8_t)tx_power;
    memcpy(buf + pos, enc, enc_len);
    return pos + enc_len;
}

size_t ble_adv_ad_eddystone_uid(uint8_t *buf, size_t off, size_t cap, int8_t tx_power,
                                const uint8_t ns[BLE_EDDYSTONE_UID_NS_LEN],
                                const uint8_t instance[BLE_EDDYSTONE_UID_INST_LEN])
{
    if (ns == NULL || instance == NULL) {
        return 0u;
    }
    size_t data_len = 2u + 1u + 1u + BLE_EDDYSTONE_UID_NS_LEN + BLE_EDDYSTONE_UID_INST_LEN + 2u;
    size_t pos = ad_reserve(buf, off, cap, data_len, BLE_AD_TYPE_SVC_DATA16);
    if (pos == 0u) {
        return 0u;
    }
    buf[pos++] = (uint8_t)(BLE_EDDYSTONE_UUID & 0xFFu);
    buf[pos++] = (uint8_t)((BLE_EDDYSTONE_UUID >> 8) & 0xFFu);
    buf[pos++] = BLE_EDDYSTONE_FRAME_UID;
    buf[pos++] = (uint8_t)tx_power;
    memcpy(buf + pos, ns, BLE_EDDYSTONE_UID_NS_LEN);
    pos += BLE_EDDYSTONE_UID_NS_LEN;
    memcpy(buf + pos, instance, BLE_EDDYSTONE_UID_INST_LEN);
    pos += BLE_EDDYSTONE_UID_INST_LEN;
    buf[pos++] = 0x00u; /* RFU */
    buf[pos++] = 0x00u;
    return pos;
}

size_t ble_adv_build_ibeacon(uint8_t *out, size_t cap, const uint8_t uuid[16], uint16_t major,
                             uint16_t minor, int8_t tx_power)
{
    size_t n = ble_adv_ad_flags(out, 0u, cap, BLE_AD_FLAG_DEFAULT);
    if (n == 0u) {
        return 0u;
    }
    return ble_adv_ad_ibeacon(out, n, cap, uuid, major, minor, tx_power);
}

size_t ble_adv_build_eddystone_url(uint8_t *out, size_t cap, int8_t tx_power, const char *url)
{
    size_t n = ble_adv_ad_flags(out, 0u, cap, BLE_AD_FLAG_DEFAULT);
    if (n == 0u) {
        return 0u;
    }
    return ble_adv_ad_eddystone_url(out, n, cap, tx_power, url);
}

size_t ble_adv_build_eddystone_uid(uint8_t *out, size_t cap, int8_t tx_power,
                                   const uint8_t ns[BLE_EDDYSTONE_UID_NS_LEN],
                                   const uint8_t instance[BLE_EDDYSTONE_UID_INST_LEN])
{
    size_t n = ble_adv_ad_flags(out, 0u, cap, BLE_AD_FLAG_DEFAULT);
    if (n == 0u) {
        return 0u;
    }
    return ble_adv_ad_eddystone_uid(out, n, cap, tx_power, ns, instance);
}
