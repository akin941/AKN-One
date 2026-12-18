/*
 * wps_core.c — pure WSC/WPS attribute codec and message classification
 * (wps_core.h, TASKS.md AKN-0027, ADR-0075). No ESP-IDF header, no crypto,
 * no clock and no I/O; all layouts are bounded and host-tested.
 */
#include "wps_core.h"

#include <string.h>

/* --- bounded attribute encoder ------------------------------------------ */

bool wps_builder_init(wps_builder_t *b, uint8_t *out, size_t cap)
{
    if (b == NULL) {
        return false;
    }
    b->buf = out;
    b->cap = (out != NULL) ? cap : 0u;
    b->len = 0u;
    return out != NULL && cap > 0u;
}

akn_err_t wps_tlv_put(wps_builder_t *b, uint16_t id, const uint8_t *value, size_t len)
{
    if (b == NULL || b->buf == NULL || (len > 0u && value == NULL)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (len > WPS_TLV_MAX_VALUE) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    size_t need = WPS_TLV_HDR_LEN + len;
    if (b->len > b->cap || need > b->cap - b->len) {
        return AKN_ERR_NO_SPACE;
    }
    uint8_t *p = b->buf + b->len;
    p[0] = (uint8_t)((id >> 8) & 0xFFu);
    p[1] = (uint8_t)(id & 0xFFu);
    p[2] = (uint8_t)((len >> 8) & 0xFFu);
    p[3] = (uint8_t)(len & 0xFFu);
    if (len > 0u) {
        memcpy(p + WPS_TLV_HDR_LEN, value, len);
    }
    b->len += need;
    return AKN_OK;
}

akn_err_t wps_tlv_put_u8(wps_builder_t *b, uint16_t id, uint8_t value)
{
    return wps_tlv_put(b, id, &value, 1u);
}

akn_err_t wps_tlv_put_u16_be(wps_builder_t *b, uint16_t id, uint16_t value)
{
    uint8_t bytes[2] = {(uint8_t)((value >> 8) & 0xFFu), (uint8_t)(value & 0xFFu)};
    return wps_tlv_put(b, id, bytes, sizeof bytes);
}

/* --- decoder ------------------------------------------------------------ */

akn_err_t wps_tlv_parse(const uint8_t *buf, size_t len, wps_attr_list_t *out)
{
    if (out == NULL || (buf == NULL && len > 0u)) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    size_t pos = 0u;
    while (pos < len) {
        if (len - pos < WPS_TLV_HDR_LEN) {
            memset(out, 0, sizeof(*out));
            return AKN_ERR_INVALID_ARG;
        }
        uint16_t id = (uint16_t)(((uint16_t)buf[pos] << 8) | (uint16_t)buf[pos + 1u]);
        uint16_t vlen = (uint16_t)(((uint16_t)buf[pos + 2u] << 8) | (uint16_t)buf[pos + 3u]);
        pos += WPS_TLV_HDR_LEN;
        if ((size_t)vlen > len - pos) {
            memset(out, 0, sizeof(*out));
            return AKN_ERR_INVALID_ARG;
        }
        if (out->count >= WPS_TLV_MAX_ATTRS) {
            memset(out, 0, sizeof(*out));
            return AKN_ERR_NOT_SUPPORTED;
        }
        for (uint8_t i = 0u; i < out->count; i++) {
            if (out->attrs[i].id == id) {
                out->duplicate = true;
                break;
            }
        }
        wps_attr_t *a = &out->attrs[out->count];
        a->id = id;
        a->len = vlen;
        a->offset = pos;
        out->count++;
        pos += vlen;
    }
    return AKN_OK;
}

const wps_attr_t *wps_tlv_find(const wps_attr_list_t *list, uint16_t id)
{
    if (list == NULL) {
        return NULL;
    }
    for (uint8_t i = 0u; i < list->count; i++) {
        if (list->attrs[i].id == id) {
            return &list->attrs[i];
        }
    }
    return NULL;
}

bool wps_tlv_has_id(const wps_attr_list_t *list, uint16_t id)
{
    return wps_tlv_find(list, id) != NULL;
}

bool wps_tlv_has_duplicate(const wps_attr_list_t *list)
{
    return list != NULL && list->duplicate;
}

const uint8_t *wps_tlv_value(const uint8_t *buf, const wps_attr_t *attr)
{
    if (buf == NULL || attr == NULL) {
        return NULL;
    }
    return buf + attr->offset;
}

akn_err_t wps_get_u8(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                     uint8_t *out)
{
    if (buf == NULL || list == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    const wps_attr_t *a = wps_tlv_find(list, id);
    if (a == NULL) {
        return AKN_ERR_NOT_FOUND;
    }
    if (a->len != 1u) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = buf[a->offset];
    return AKN_OK;
}

akn_err_t wps_get_u16_be(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                         uint16_t *out)
{
    if (buf == NULL || list == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    const wps_attr_t *a = wps_tlv_find(list, id);
    if (a == NULL) {
        return AKN_ERR_NOT_FOUND;
    }
    if (a->len != 2u) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = (uint16_t)(((uint16_t)buf[a->offset] << 8) | (uint16_t)buf[a->offset + 1u]);
    return AKN_OK;
}

akn_err_t wps_get_bytes(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                        size_t max_len, const uint8_t **out, size_t *out_len)
{
    if (buf == NULL || list == NULL || out == NULL || out_len == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    const wps_attr_t *a = wps_tlv_find(list, id);
    if (a == NULL) {
        return AKN_ERR_NOT_FOUND;
    }
    if (a->len == 0u || (max_len != 0u && (size_t)a->len > max_len)) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = buf + a->offset;
    *out_len = (size_t)a->len;
    return AKN_OK;
}

akn_err_t wps_get_fixed(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                        uint8_t *out, size_t expected_len)
{
    if (buf == NULL || list == NULL || out == NULL || expected_len == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    const wps_attr_t *a = wps_tlv_find(list, id);
    if (a == NULL) {
        return AKN_ERR_NOT_FOUND;
    }
    if ((size_t)a->len != expected_len) {
        return AKN_ERR_INVALID_ARG;
    }
    memcpy(out, buf + a->offset, expected_len);
    return AKN_OK;
}

akn_err_t wps_get_nonce(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                        uint8_t out[WPS_NONCE_LEN])
{
    return wps_get_fixed(buf, list, id, out, WPS_NONCE_LEN);
}

akn_err_t wps_get_mac(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                      uint8_t out[WPS_MAC_LEN])
{
    return wps_get_fixed(buf, list, id, out, WPS_MAC_LEN);
}

akn_err_t wps_get_uuid(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                       uint8_t out[WPS_UUID_LEN])
{
    return wps_get_fixed(buf, list, id, out, WPS_UUID_LEN);
}

/* --- WSC vendor IE ------------------------------------------------------ */

size_t wps_ie_build(const uint8_t *payload, size_t payload_len, uint8_t *out, size_t cap)
{
    if (out == NULL || (payload == NULL && payload_len > 0u)) {
        return 0u;
    }
    if (payload_len > WPS_IE_MAX_PAYLOAD) {
        return 0u;
    }
    size_t total = 2u + WPS_IE_HDR_LEN + payload_len;
    if (cap < total) {
        return 0u;
    }
    out[0] = WPS_IE_EID;
    out[1] = (uint8_t)(WPS_IE_HDR_LEN + payload_len);
    out[2] = WPS_OUI_0;
    out[3] = WPS_OUI_1;
    out[4] = WPS_OUI_2;
    out[5] = WPS_OUI_TYPE;
    if (payload_len > 0u) {
        memcpy(out + 6u, payload, payload_len);
    }
    return total;
}

akn_err_t wps_ie_parse(const uint8_t *ie, size_t len, const uint8_t **payload,
                       size_t *payload_len)
{
    if (ie == NULL || payload == NULL || payload_len == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (len < 2u + WPS_IE_HDR_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    if (ie[0] != WPS_IE_EID) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t ie_len = ie[1];
    if (ie_len < WPS_IE_HDR_LEN || ie_len > len - 2u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (ie[2] != WPS_OUI_0 || ie[3] != WPS_OUI_1 || ie[4] != WPS_OUI_2 ||
        ie[5] != WPS_OUI_TYPE) {
        return AKN_ERR_INVALID_ARG;
    }
    *payload = ie + 6u;
    *payload_len = ie_len - WPS_IE_HDR_LEN;
    return AKN_OK;
}

/* --- message classification and validation ------------------------------ */

wps_msg_kind_t wps_msg_kind_from_type(uint8_t msg_type)
{
    switch (msg_type) {
        case WPS_MSGTYPE_M1:
            return WPS_MSG_M1;
        case WPS_MSGTYPE_M2:
            return WPS_MSG_M2;
        case WPS_MSGTYPE_M2D:
            return WPS_MSG_M2D;
        case WPS_MSGTYPE_M3:
            return WPS_MSG_M3;
        case WPS_MSGTYPE_M4:
            return WPS_MSG_M4;
        case WPS_MSGTYPE_M5:
            return WPS_MSG_M5;
        case WPS_MSGTYPE_M6:
            return WPS_MSG_M6;
        case WPS_MSGTYPE_M7:
            return WPS_MSG_M7;
        case WPS_MSGTYPE_M8:
            return WPS_MSG_M8;
        case WPS_MSGTYPE_ACK:
            return WPS_MSG_ACK;
        case WPS_MSGTYPE_NACK:
            return WPS_MSG_NACK;
        case WPS_MSGTYPE_MSG:
            return WPS_MSG_MSG;
        case WPS_MSGTYPE_DONE:
            return WPS_MSG_DONE;
        default:
            return WPS_MSG_UNKNOWN;
    }
}

const char *wps_msg_kind_str(wps_msg_kind_t kind)
{
    switch (kind) {
        case WPS_MSG_UNKNOWN:
            return "?";
        case WPS_MSG_M1:
            return "M1";
        case WPS_MSG_M2:
            return "M2";
        case WPS_MSG_M2D:
            return "M2D";
        case WPS_MSG_M3:
            return "M3";
        case WPS_MSG_M4:
            return "M4";
        case WPS_MSG_M5:
            return "M5";
        case WPS_MSG_M6:
            return "M6";
        case WPS_MSG_M7:
            return "M7";
        case WPS_MSG_M8:
            return "M8";
        case WPS_MSG_ACK:
            return "ACK";
        case WPS_MSG_NACK:
            return "NACK";
        case WPS_MSG_MSG:
            return "MSG";
        case WPS_MSG_DONE:
            return "Done";
    }
    return "?";
}

const char *wps_attr_name(uint16_t id)
{
    switch (id) {
        case WPS_ATTR_VERSION:
            return "Version";
        case WPS_ATTR_MSG_TYPE:
            return "Message Type";
        case WPS_ATTR_REQUEST_TYPE:
            return "Request Type";
        case WPS_ATTR_DEV_PASSWORD_ID:
            return "Device Password ID";
        case WPS_ATTR_MAC_ADDRESS:
            return "MAC Address";
        case WPS_ATTR_ENROLLEE_NONCE:
            return "Enrollee Nonce";
        case WPS_ATTR_REGISTRAR_NONCE:
            return "Registrar Nonce";
        case WPS_ATTR_PUBLIC_KEY:
            return "Public Key";
        case WPS_ATTR_ENCRYPTED_SETTINGS:
            return "Encrypted Settings";
        case WPS_ATTR_CREDENTIAL:
            return "Credential";
        case WPS_ATTR_SSID:
            return "SSID";
        case WPS_ATTR_NETWORK_KEY:
            return "Network Key";
        case WPS_ATTR_NETWORK_KEY_INDEX:
            return "Network Key Index";
        case WPS_ATTR_AUTH_TYPE_FLAGS:
            return "Auth Type Flags";
        case WPS_ATTR_ENCRYPTION_TYPE_FLAGS:
            return "Encryption Type Flags";
        case WPS_ATTR_CONFIG_METHODS:
            return "Config Methods";
        case WPS_ATTR_MANUFACTURER:
            return "Manufacturer";
        case WPS_ATTR_MODEL_NAME:
            return "Model Name";
        case WPS_ATTR_MODEL_NUMBER:
            return "Model Number";
        case WPS_ATTR_PRIMARY_DEVICE_TYPE:
            return "Primary Device Type";
        case WPS_ATTR_UUID_E:
            return "UUID-E";
        case WPS_ATTR_UUID_R:
            return "UUID-R";
        case WPS_ATTR_SELECTED_REGISTRAR:
            return "Selected Registrar";
        case WPS_ATTR_AP_SETUP_LOCKED:
            return "AP Setup Locked";
        case WPS_ATTR_SERIAL_NUMBER:
            return "Serial Number";
        case WPS_ATTR_WPS_STATE:
            return "WPS State";
        case WPS_ATTR_E_HASH1:
            return "E-Hash1";
        case WPS_ATTR_E_HASH2:
            return "E-Hash2";
        case WPS_ATTR_E_SNONCE1:
            return "E-SNonce1";
        case WPS_ATTR_E_SNONCE2:
            return "E-SNonce2";
        case WPS_ATTR_R_HASH1:
            return "R-Hash1";
        case WPS_ATTR_R_HASH2:
            return "R-Hash2";
        case WPS_ATTR_R_SNONCE1:
            return "R-SNonce1";
        case WPS_ATTR_R_SNONCE2:
            return "R-SNonce2";
        case WPS_ATTR_AUTHENTICATOR:
            return "Authenticator";
        case WPS_ATTR_KEY_WRAP_AUTH:
            return "Key Wrap Authenticator";
        default:
            return "unknown";
    }
}

static bool attr_fixed_len(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                           size_t want)
{
    const wps_attr_t *a = wps_tlv_find(list, id);
    return a != NULL && (size_t)a->len == want && wps_tlv_value(buf, a) != NULL;
}

static bool attr_blob_ok(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                         size_t max_len)
{
    const wps_attr_t *a = wps_tlv_find(list, id);
    return a != NULL && a->len > 0u && (size_t)a->len <= max_len &&
           wps_tlv_value(buf, a) != NULL;
}

bool wps_msg_valid(const uint8_t *payload, const wps_msg_t *msg)
{
    if (payload == NULL || msg == NULL) {
        return false;
    }
    if (msg->attrs.duplicate || msg->kind == WPS_MSG_UNKNOWN) {
        return false;
    }
    if (msg->version != WPS_VERSION_1_0 && msg->version != WPS_VERSION_2_0) {
        return false;
    }
    if (wps_msg_kind_from_type(msg->msg_type) != msg->kind) {
        return false;
    }
    uint8_t version = 0u;
    uint8_t msg_type = 0u;
    if (wps_get_u8(payload, &msg->attrs, WPS_ATTR_VERSION, &version) != AKN_OK ||
        wps_get_u8(payload, &msg->attrs, WPS_ATTR_MSG_TYPE, &msg_type) != AKN_OK) {
        return false;
    }
    if (version != msg->version || msg_type != msg->msg_type) {
        return false;
    }

    switch (msg->kind) {
        case WPS_MSG_M1:
            return attr_fixed_len(payload, &msg->attrs, WPS_ATTR_ENROLLEE_NONCE, WPS_NONCE_LEN) &&
                   attr_blob_ok(payload, &msg->attrs, WPS_ATTR_PUBLIC_KEY, WPS_PUBKEY_LEN) &&
                   attr_fixed_len(payload, &msg->attrs, WPS_ATTR_MAC_ADDRESS, WPS_MAC_LEN);
        case WPS_MSG_M2:
            return attr_fixed_len(payload, &msg->attrs, WPS_ATTR_ENROLLEE_NONCE, WPS_NONCE_LEN) &&
                   attr_fixed_len(payload, &msg->attrs, WPS_ATTR_REGISTRAR_NONCE, WPS_NONCE_LEN) &&
                   attr_blob_ok(payload, &msg->attrs, WPS_ATTR_PUBLIC_KEY, WPS_PUBKEY_LEN);
        case WPS_MSG_M2D:
            return attr_fixed_len(payload, &msg->attrs, WPS_ATTR_ENROLLEE_NONCE, WPS_NONCE_LEN) &&
                   attr_fixed_len(payload, &msg->attrs, WPS_ATTR_REGISTRAR_NONCE, WPS_NONCE_LEN) &&
                   attr_blob_ok(payload, &msg->attrs, WPS_ATTR_PUBLIC_KEY, WPS_PUBKEY_LEN) &&
                   attr_blob_ok(payload, &msg->attrs, WPS_ATTR_ENCRYPTED_SETTINGS, 0xFFFFu);
        case WPS_MSG_M3:
            /* Enrollee -> Registrar: Registrar Nonce + E-Hash1/2. */
            return attr_fixed_len(payload, &msg->attrs, WPS_ATTR_REGISTRAR_NONCE,
                                  WPS_NONCE_LEN) &&
                   attr_fixed_len(payload, &msg->attrs, WPS_ATTR_E_HASH1, 32u) &&
                   attr_fixed_len(payload, &msg->attrs, WPS_ATTR_E_HASH2, 32u);
        case WPS_MSG_M4:
            /* Registrar -> Enrollee: Enrollee Nonce + R-Hash1/2 + Encrypted Settings. */
            return attr_fixed_len(payload, &msg->attrs, WPS_ATTR_ENROLLEE_NONCE,
                                  WPS_NONCE_LEN) &&
                   attr_fixed_len(payload, &msg->attrs, WPS_ATTR_R_HASH1, 32u) &&
                   attr_fixed_len(payload, &msg->attrs, WPS_ATTR_R_HASH2, 32u) &&
                   attr_blob_ok(payload, &msg->attrs, WPS_ATTR_ENCRYPTED_SETTINGS, 0xFFFFu);
        case WPS_MSG_M5:
        case WPS_MSG_M7:
            /* Enrollee -> Registrar: Registrar Nonce + Encrypted Settings. */
            return attr_fixed_len(payload, &msg->attrs, WPS_ATTR_REGISTRAR_NONCE,
                                  WPS_NONCE_LEN) &&
                   attr_blob_ok(payload, &msg->attrs, WPS_ATTR_ENCRYPTED_SETTINGS, 0xFFFFu);
        case WPS_MSG_M6:
            /* Registrar -> Enrollee: Enrollee Nonce + Encrypted Settings. */
            return attr_fixed_len(payload, &msg->attrs, WPS_ATTR_ENROLLEE_NONCE,
                                  WPS_NONCE_LEN) &&
                   attr_blob_ok(payload, &msg->attrs, WPS_ATTR_ENCRYPTED_SETTINGS, 0xFFFFu);
        case WPS_MSG_M8:
            /* Registrar -> Enrollee: Enrollee Nonce + Encrypted Settings (Credential inside). */
            return attr_fixed_len(payload, &msg->attrs, WPS_ATTR_ENROLLEE_NONCE,
                                  WPS_NONCE_LEN) &&
                   attr_blob_ok(payload, &msg->attrs, WPS_ATTR_ENCRYPTED_SETTINGS, 0xFFFFu);
        case WPS_MSG_ACK:
        case WPS_MSG_NACK:
        case WPS_MSG_MSG:
        case WPS_MSG_DONE:
            return true;
        case WPS_MSG_UNKNOWN:
            break;
    }
    return false;
}

akn_err_t wps_msg_parse(const uint8_t *payload, size_t len, wps_msg_t *out)
{
    if (payload == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    akn_err_t err = wps_tlv_parse(payload, len, &out->attrs);
    if (err != AKN_OK) {
        memset(out, 0, sizeof(*out));
        return err;
    }
    if (out->attrs.duplicate) {
        memset(out, 0, sizeof(*out));
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t version = 0u;
    uint8_t msg_type = 0u;
    if (wps_get_u8(payload, &out->attrs, WPS_ATTR_VERSION, &version) != AKN_OK ||
        wps_get_u8(payload, &out->attrs, WPS_ATTR_MSG_TYPE, &msg_type) != AKN_OK) {
        memset(out, 0, sizeof(*out));
        return AKN_ERR_INVALID_ARG;
    }
    wps_msg_kind_t kind = wps_msg_kind_from_type(msg_type);
    if (kind == WPS_MSG_UNKNOWN) {
        memset(out, 0, sizeof(*out));
        return AKN_ERR_NOT_SUPPORTED;
    }
    out->kind = kind;
    out->msg_type = msg_type;
    out->version = version;
    if (!wps_msg_valid(payload, out)) {
        memset(out, 0, sizeof(*out));
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

akn_err_t wps_msg_get_u8(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                         uint8_t *out)
{
    if (msg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return wps_get_u8(payload, &msg->attrs, id, out);
}

akn_err_t wps_msg_get_u16_be(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                             uint16_t *out)
{
    if (msg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return wps_get_u16_be(payload, &msg->attrs, id, out);
}

akn_err_t wps_msg_get_bytes(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                            size_t max_len, const uint8_t **out, size_t *out_len)
{
    if (msg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return wps_get_bytes(payload, &msg->attrs, id, max_len, out, out_len);
}

akn_err_t wps_msg_get_nonce(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                            uint8_t out[WPS_NONCE_LEN])
{
    if (msg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return wps_get_nonce(payload, &msg->attrs, id, out);
}

akn_err_t wps_msg_get_mac(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                          uint8_t out[WPS_MAC_LEN])
{
    if (msg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return wps_get_mac(payload, &msg->attrs, id, out);
}

akn_err_t wps_msg_get_encrypted_settings(const uint8_t *payload, const wps_msg_t *msg,
                                         const uint8_t **out, size_t *out_len)
{
    if (msg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return wps_get_bytes(payload, &msg->attrs, WPS_ATTR_ENCRYPTED_SETTINGS, 0xFFFFu, out,
                         out_len);
}

akn_err_t wps_msg_get_public_key(const uint8_t *payload, const wps_msg_t *msg,
                                 const uint8_t **out, size_t *out_len)
{
    if (msg == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return wps_get_bytes(payload, &msg->attrs, WPS_ATTR_PUBLIC_KEY, WPS_PUBKEY_LEN, out,
                         out_len);
}

/* --- M1/M2 skeleton builders -------------------------------------------- */

static uint8_t build_version(uint8_t version)
{
    return version == 0u ? WPS_VERSION_1_0 : version;
}

static bool version_ok(uint8_t version)
{
    return version == WPS_VERSION_1_0 || version == WPS_VERSION_2_0;
}

size_t wps_build_m1(const wps_m1_t *cfg, uint8_t *out, size_t cap)
{
    if (cfg == NULL || out == NULL) {
        return 0u;
    }
    uint8_t version = build_version(cfg->version);
    if (!version_ok(version) || cfg->public_key == NULL || cfg->public_key_len == 0u ||
        cfg->public_key_len > WPS_PUBKEY_LEN) {
        return 0u;
    }
    size_t need = (WPS_TLV_HDR_LEN + 1u) * 2u + (WPS_TLV_HDR_LEN + WPS_MAC_LEN) +
                  (WPS_TLV_HDR_LEN + WPS_NONCE_LEN) +
                  (WPS_TLV_HDR_LEN + cfg->public_key_len) +
                  (cfg->include_uuid_e ? (WPS_TLV_HDR_LEN + WPS_UUID_LEN) : 0u);
    if (out == NULL || cap < need) {
        return 0u;
    }
    wps_builder_t b;
    if (!wps_builder_init(&b, out, cap)) {
        return 0u;
    }
    if (wps_tlv_put_u8(&b, WPS_ATTR_VERSION, version) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M1) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_MAC_ADDRESS, cfg->mac, WPS_MAC_LEN) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, cfg->enrollee_nonce, WPS_NONCE_LEN) !=
            AKN_OK) {
        return 0u;
    }
    if (cfg->include_uuid_e &&
        wps_tlv_put(&b, WPS_ATTR_UUID_E, cfg->uuid_e, WPS_UUID_LEN) != AKN_OK) {
        return 0u;
    }
    if (wps_tlv_put(&b, WPS_ATTR_PUBLIC_KEY, cfg->public_key, cfg->public_key_len) != AKN_OK) {
        return 0u;
    }
    return b.len;
}

size_t wps_build_m2(const wps_m2_t *cfg, uint8_t *out, size_t cap)
{
    if (cfg == NULL || out == NULL) {
        return 0u;
    }
    uint8_t version = build_version(cfg->version);
    if (!version_ok(version) || cfg->public_key == NULL || cfg->public_key_len == 0u ||
        cfg->public_key_len > WPS_PUBKEY_LEN) {
        return 0u;
    }
    if (cfg->include_encrypted &&
        (cfg->encrypted_settings == NULL || cfg->encrypted_settings_len == 0u ||
         cfg->encrypted_settings_len > WPS_TLV_MAX_VALUE)) {
        return 0u;
    }
    size_t need = (WPS_TLV_HDR_LEN + 1u) * 2u + (WPS_TLV_HDR_LEN + WPS_NONCE_LEN) * 2u +
                  (WPS_TLV_HDR_LEN + cfg->public_key_len) +
                  (cfg->include_encrypted
                       ? (WPS_TLV_HDR_LEN + cfg->encrypted_settings_len)
                       : 0u);
    if (out == NULL || cap < need) {
        return 0u;
    }
    wps_builder_t b;
    if (!wps_builder_init(&b, out, cap)) {
        return 0u;
    }
    uint8_t type = cfg->include_encrypted ? WPS_MSGTYPE_M2D : WPS_MSGTYPE_M2;
    if (wps_tlv_put_u8(&b, WPS_ATTR_VERSION, version) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, type) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, cfg->enrollee_nonce, WPS_NONCE_LEN) !=
            AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, cfg->registrar_nonce, WPS_NONCE_LEN) !=
            AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_PUBLIC_KEY, cfg->public_key, cfg->public_key_len) != AKN_OK) {
        return 0u;
    }
    if (cfg->include_encrypted &&
        wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, cfg->encrypted_settings,
                    cfg->encrypted_settings_len) != AKN_OK) {
        return 0u;
    }
    return b.len;
}
