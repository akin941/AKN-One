/*
 * wps_air_core.c — pure WPS on-air registration engine (wps_air_core.h,
 * TASKS.md AKN-0028, ADR-0081). Independent clean implementation of the WSC
 * Enrollee flow (802.11 auth/assoc, EAPOL/EAP Expanded Simple Config, M1-M8,
 * DH group 5, AES/HMAC/KDF, credential extraction, bounded state machine).
 * No ESP-IDF headers, no heap, no logging.
 */
#include "wps_air_core.h"

#include <string.h>

/* --- byte helpers -------------------------------------------------------- */

static uint16_t rd_le16(const uint8_t *p)
{
    return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint16_t rd_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint32_t rd_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static void wr_le16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v & 0xFFu);
    p[1] = (uint8_t)(v >> 8);
}

static void wr_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFFu);
}

static void wr_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static bool cfg_version_ok(uint8_t version, uint8_t *out)
{
    if (version == 0u) {
        *out = WPS_VERSION_1_0;
        return true;
    }
    if (version == WPS_VERSION_1_0 || version == WPS_VERSION_2_0) {
        *out = version;
        return true;
    }
    return false;
}

void wps_air_cfg_default(wps_air_cfg_t *cfg, const uint8_t bssid[WPS_MAC_LEN],
                         const uint8_t sta_mac[WPS_MAC_LEN], const uint8_t *ssid,
                         size_t ssid_len)
{
    if (cfg == NULL) {
        return;
    }
    memset(cfg, 0, sizeof(*cfg));
    if (bssid != NULL) {
        memcpy(cfg->bssid, bssid, WPS_MAC_LEN);
    }
    if (sta_mac != NULL) {
        memcpy(cfg->sta_mac, sta_mac, WPS_MAC_LEN);
    }
    if (ssid != NULL && ssid_len > 0u && ssid_len <= sizeof cfg->ssid) {
        memcpy(cfg->ssid, ssid, ssid_len);
        cfg->ssid_len = (uint8_t)ssid_len;
    }
    cfg->version = WPS_VERSION_1_0;
    cfg->auth_type = 0x0020u; /* WPA2-PSK */
    cfg->encr_type = 0x0008u; /* AES */
}

/* --- 802.11 management / data frames ------------------------------------- */

size_t wps_air_dot11_mgmt_header(uint16_t fc, const uint8_t bssid[WPS_MAC_LEN],
                                 const uint8_t sta_mac[WPS_MAC_LEN], uint16_t seq_ctrl,
                                 uint8_t *out, size_t cap)
{
    if (bssid == NULL || sta_mac == NULL || out == NULL || cap < WPS_DOT11_HDR_LEN) {
        return 0u;
    }
    wr_le16(&out[0], fc);
    wr_le16(&out[2], 0u);
    memcpy(&out[4], bssid, WPS_MAC_LEN);  /* addr1 = BSSID */
    memcpy(&out[10], sta_mac, WPS_MAC_LEN); /* addr2 = STA */
    memcpy(&out[16], bssid, WPS_MAC_LEN); /* addr3 = BSSID */
    wr_le16(&out[22], seq_ctrl);
    return WPS_DOT11_HDR_LEN;
}

size_t wps_air_build_auth_req(const wps_air_cfg_t *cfg, uint16_t seq_ctrl, uint8_t *out,
                              size_t cap)
{
    if (cfg == NULL || out == NULL || cap < WPS_DOT11_HDR_LEN + 6u) {
        return 0u;
    }
    size_t n = wps_air_dot11_mgmt_header(WPS_DOT11_SUBTYPE_AUTH, cfg->bssid, cfg->sta_mac,
                                         seq_ctrl, out, cap);
    if (n == 0u) {
        return 0u;
    }
    wr_le16(&out[n], 0x0000u);      /* open system */
    wr_le16(&out[n + 2u], 0x0001u); /* sequence 1 */
    wr_le16(&out[n + 4u], 0x0000u); /* status 0 */
    return n + 6u;
}

static size_t ie_put(uint8_t *out, size_t cap, size_t off, uint8_t id, const uint8_t *data,
                     size_t len)
{
    if (len > 255u || off + 2u + len > cap) {
        return 0u;
    }
    out[off] = id;
    out[off + 1u] = (uint8_t)len;
    if (len > 0u) {
        memcpy(&out[off + 2u], data, len);
    }
    return off + 2u + len;
}

size_t wps_air_build_assoc_req(const wps_air_cfg_t *cfg, uint16_t seq_ctrl, uint8_t *out,
                               size_t cap)
{
    static const uint8_t k_rates[8] = {0x82u, 0x84u, 0x8Bu, 0x96u,
                                       0x0Cu, 0x12u, 0x18u, 0x24u};
    static const uint8_t k_ext_rates[4] = {0x30u, 0x48u, 0x60u, 0x6Cu};
    static const uint8_t k_wsc_ie[16] = {0xDDu, 0x0Eu, 0x00u, 0x50u, 0xF2u, 0x04u,
                                         0x10u, 0x4Au, 0x00u, 0x01u, 0x10u, 0x10u,
                                         0x3Au, 0x00u, 0x01u, 0x02u};
    if (cfg == NULL || out == NULL || cfg->ssid_len > sizeof cfg->ssid ||
        cap < WPS_DOT11_HDR_LEN + 4u) {
        return 0u;
    }
    size_t n = wps_air_dot11_mgmt_header(WPS_DOT11_SUBTYPE_ASSOC_REQ, cfg->bssid,
                                         cfg->sta_mac, seq_ctrl, out, cap);
    if (n == 0u || n + 4u > cap) {
        return 0u;
    }
    wr_le16(&out[n], 0x0431u); /* ESS | Privacy | ShortPreamble | ShortSlot */
    wr_le16(&out[n + 2u], 0x000Au);
    n += 4u;
    n = ie_put(out, cap, n, 0x00u, cfg->ssid, cfg->ssid_len);
    if (n == 0u) {
        return 0u;
    }
    n = ie_put(out, cap, n, 0x01u, k_rates, sizeof k_rates);
    if (n == 0u) {
        return 0u;
    }
    n = ie_put(out, cap, n, 0x32u, k_ext_rates, sizeof k_ext_rates);
    if (n == 0u) {
        return 0u;
    }
    n = ie_put(out, cap, n, 0xDDu, &k_wsc_ie[2], sizeof k_wsc_ie - 2u);
    return n;
}

static bool mgmt_resp_ok(const uint8_t *frame, size_t len, uint16_t sub_fc,
                         const uint8_t bssid[WPS_MAC_LEN],
                         const uint8_t sta_mac[WPS_MAC_LEN], size_t min_body)
{
    if (frame == NULL || bssid == NULL || sta_mac == NULL) {
        return false;
    }
    if (len < WPS_DOT11_HDR_LEN + min_body) {
        return false;
    }
    uint16_t fc = rd_le16(&frame[0]);
    if ((fc & 0x00FCu) != (sub_fc & 0x00FCu)) {
        return false;
    }
    if (memcmp(&frame[4], sta_mac, WPS_MAC_LEN) != 0 ||
        memcmp(&frame[10], bssid, WPS_MAC_LEN) != 0 ||
        memcmp(&frame[16], bssid, WPS_MAC_LEN) != 0) {
        return false;
    }
    return true;
}

akn_err_t wps_air_parse_auth_resp(const uint8_t *frame, size_t len,
                                  const uint8_t bssid[WPS_MAC_LEN],
                                  const uint8_t sta_mac[WPS_MAC_LEN], uint16_t *status)
{
    if (status == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *status = 0xFFFFu;
    if (!mgmt_resp_ok(frame, len, WPS_DOT11_SUBTYPE_AUTH, bssid, sta_mac, 6u)) {
        return AKN_ERR_INVALID_ARG;
    }
    const uint8_t *body = &frame[WPS_DOT11_HDR_LEN];
    if (rd_le16(&body[0]) != 0x0000u) {
        return AKN_ERR_INVALID_ARG;
    }
    *status = rd_le16(&body[4]);
    return AKN_OK;
}

akn_err_t wps_air_parse_assoc_resp(const uint8_t *frame, size_t len,
                                   const uint8_t bssid[WPS_MAC_LEN],
                                   const uint8_t sta_mac[WPS_MAC_LEN], uint16_t *status)
{
    if (status == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *status = 0xFFFFu;
    if (!mgmt_resp_ok(frame, len, WPS_DOT11_SUBTYPE_ASSOC_RESP, bssid, sta_mac, 6u)) {
        return AKN_ERR_INVALID_ARG;
    }
    *status = rd_le16(&frame[WPS_DOT11_HDR_LEN + 2u]);
    return AKN_OK;
}

size_t wps_air_build_data_frame(const uint8_t bssid[WPS_MAC_LEN],
                                const uint8_t sta_mac[WPS_MAC_LEN], uint16_t seq_ctrl,
                                const uint8_t *eapol, size_t eapol_len, uint8_t *out,
                                size_t cap)
{
    static const uint8_t k_snap[8] = {0xAAu, 0xAAu, 0x03u, 0x00u,
                                      0x00u, 0x00u, 0x88u, 0x8Eu};
    if (bssid == NULL || sta_mac == NULL || eapol == NULL || eapol_len == 0u || out == NULL ||
        cap < WPS_DOT11_HDR_LEN + sizeof k_snap + eapol_len) {
        return 0u;
    }
    wr_le16(&out[0], WPS_DOT11_FC_DATA_TODS);
    wr_le16(&out[2], 0u);
    memcpy(&out[4], bssid, WPS_MAC_LEN);    /* addr1 = BSSID */
    memcpy(&out[10], sta_mac, WPS_MAC_LEN); /* addr2 = STA */
    memcpy(&out[16], bssid, WPS_MAC_LEN);   /* addr3 = BSSID */
    wr_le16(&out[22], seq_ctrl);
    memcpy(&out[WPS_DOT11_HDR_LEN], k_snap, sizeof k_snap);
    memcpy(&out[WPS_DOT11_HDR_LEN + sizeof k_snap], eapol, eapol_len);
    return WPS_DOT11_HDR_LEN + sizeof k_snap + eapol_len;
}

/* --- EAPOL/EAP builders and parser --------------------------------------- */

size_t wps_air_build_eapol_start(uint8_t *out, size_t cap)
{
    if (out == NULL || cap < 4u) {
        return 0u;
    }
    out[0] = WPS_DOT1X_VERSION;
    out[1] = WPS_DOT1X_TYPE_START;
    out[2] = 0u;
    out[3] = 0u;
    return 4u;
}

size_t wps_air_build_eap_identity(uint8_t eap_id, const uint8_t *identity,
                                  size_t identity_len, uint8_t *out, size_t cap)
{
    if (identity_len > WPS_EAP_IDENTITY_MAX || (identity == NULL && identity_len > 0u) ||
        out == NULL) {
        return 0u;
    }
    size_t eap_len = 5u + identity_len;
    if (cap < 4u + eap_len) {
        return 0u;
    }
    out[0] = WPS_DOT1X_VERSION;
    out[1] = WPS_DOT1X_TYPE_EAP;
    wr_be16(&out[2], (uint16_t)eap_len);
    out[4] = WPS_EAP_CODE_RESPONSE;
    out[5] = eap_id;
    wr_be16(&out[6], (uint16_t)eap_len);
    out[8] = WPS_EAP_TYPE_IDENTITY;
    if (identity_len > 0u) {
        memcpy(&out[9], identity, identity_len);
    }
    return 4u + eap_len;
}

size_t wps_air_build_eap_expanded(uint8_t eap_code, uint8_t eap_id, uint8_t opcode,
                                  const uint8_t *wsc, size_t wsc_len, uint8_t *out,
                                  size_t cap)
{
    if ((wsc == NULL && wsc_len > 0u) || out == NULL || wsc_len > 0xFFFFu) {
        return 0u;
    }
    size_t eap_len = 5u + 3u + 4u + 1u + wsc_len;
    if (eap_len > 0xFFFFu || cap < 4u + eap_len) {
        return 0u;
    }
    out[0] = WPS_DOT1X_VERSION;
    out[1] = WPS_DOT1X_TYPE_EAP;
    wr_be16(&out[2], (uint16_t)eap_len);
    out[4] = eap_code;
    out[5] = eap_id;
    wr_be16(&out[6], (uint16_t)eap_len);
    out[8] = WPS_EAP_TYPE_EXPANDED;
    out[9] = WPS_EAP_VENDOR_0;
    out[10] = WPS_EAP_VENDOR_1;
    out[11] = WPS_EAP_VENDOR_2;
    wr_be32(&out[12], WPS_EAP_SIMPLE_CONFIG);
    out[16] = opcode;
    if (wsc_len > 0u) {
        memcpy(&out[17], wsc, wsc_len);
    }
    return 4u + eap_len;
}

size_t wps_air_build_eap_failure(uint8_t eap_id, uint8_t *out, size_t cap)
{
    if (out == NULL || cap < 8u) {
        return 0u;
    }
    out[0] = WPS_DOT1X_VERSION;
    out[1] = WPS_DOT1X_TYPE_EAP;
    wr_be16(&out[2], 4u);
    out[4] = WPS_EAP_CODE_FAILURE;
    out[5] = eap_id;
    wr_be16(&out[6], 4u);
    return 8u;
}

akn_err_t wps_air_parse_eap_frame(const uint8_t *frame, size_t len,
                                  const uint8_t bssid[WPS_MAC_LEN],
                                  const uint8_t sta_mac[WPS_MAC_LEN], wps_air_eap_t *out)
{
    static const uint8_t k_snap[8] = {0xAAu, 0xAAu, 0x03u, 0x00u,
                                      0x00u, 0x00u, 0x88u, 0x8Eu};
    if (frame == NULL || bssid == NULL || sta_mac == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (len < WPS_DOT11_HDR_LEN + sizeof k_snap + 4u) {
        return AKN_ERR_INVALID_ARG;
    }
    uint16_t fc = rd_le16(&frame[0]);
    if ((fc & 0x00FFu) != 0x0008u || (fc & 0x0300u) != 0x0200u) {
        return AKN_ERR_INVALID_ARG; /* must be non-QoS data, FromDS=1, ToDS=0 */
    }
    if (memcmp(&frame[4], sta_mac, WPS_MAC_LEN) != 0 ||
        memcmp(&frame[10], bssid, WPS_MAC_LEN) != 0 ||
        memcmp(&frame[16], bssid, WPS_MAC_LEN) != 0) {
        return AKN_ERR_INVALID_ARG;
    }
    if (memcmp(&frame[WPS_DOT11_HDR_LEN], k_snap, sizeof k_snap) != 0) {
        return AKN_ERR_INVALID_ARG;
    }
    const uint8_t *eapol = &frame[WPS_DOT11_HDR_LEN + sizeof k_snap];
    size_t avail = len - (WPS_DOT11_HDR_LEN + sizeof k_snap);
    uint8_t ver = eapol[0];
    uint8_t typ = eapol[1];
    uint16_t eapol_len = rd_be16(&eapol[2]);
    if ((ver != 1u && ver != 2u) || (size_t)eapol_len + 4u > avail) {
        return AKN_ERR_INVALID_ARG;
    }
    if (typ != WPS_DOT1X_TYPE_EAP) {
        out->status = typ;
        return AKN_OK;
    }
    if (eapol_len < 4u) {
        return AKN_ERR_INVALID_ARG;
    }
    const uint8_t *eap = &eapol[4];
    uint8_t code = eap[0];
    uint8_t id = eap[1];
    uint16_t eap_len = rd_be16(&eap[2]);
    if (eap_len < 4u || (size_t)eap_len > (size_t)eapol_len) {
        return AKN_ERR_INVALID_ARG;
    }
    out->eap_code = code;
    out->eap_id = id;
    if (code == WPS_EAP_CODE_SUCCESS || code == WPS_EAP_CODE_FAILURE) {
        return AKN_OK;
    }
    if (eap_len < 5u) {
        return AKN_ERR_INVALID_ARG;
    }
    out->eap_type = eap[4];
    if (out->eap_type == WPS_EAP_TYPE_IDENTITY) {
        out->identity = &eap[5];
        out->identity_len = (size_t)eap_len - 5u;
        return AKN_OK;
    }
    if (out->eap_type == WPS_EAP_TYPE_EXPANDED) {
        if (eap_len < 5u + 3u + 4u + 1u) {
            return AKN_ERR_INVALID_ARG;
        }
        if (eap[5] != WPS_EAP_VENDOR_0 || eap[6] != WPS_EAP_VENDOR_1 ||
            eap[7] != WPS_EAP_VENDOR_2 || rd_be32(&eap[8]) != WPS_EAP_SIMPLE_CONFIG) {
            return AKN_ERR_INVALID_ARG;
        }
        out->is_wsc_expanded = true;
        out->wsc_opcode = eap[12];
        out->wsc = &eap[13];
        out->wsc_len = (size_t)eap_len - 13u;
        return AKN_OK;
    }
    return AKN_OK;
}

/* --- WSC message builders ------------------------------------------------ */

static uint16_t cfg_auth(uint16_t v)
{
    return v == 0u ? 0x0020u : v;
}

static uint16_t cfg_encr(uint16_t v)
{
    return v == 0u ? 0x0008u : v;
}

size_t wps_air_build_m1(const wps_air_cfg_t *cfg, const uint8_t nonce_e[WPS_NONCE_LEN],
                        const uint8_t pub_e[WPS_DH_PUBKEY_LEN], uint8_t *out, size_t cap)
{
    static const uint8_t k_dev_type[8] = {0x00u, 0x01u, 0x00u, 0x50u,
                                          0xF2u, 0x04u, 0x00u, 0x01u};
    if (cfg == NULL || nonce_e == NULL || pub_e == NULL || out == NULL) {
        return 0u;
    }
    uint8_t version = 0u;
    if (!cfg_version_ok(cfg->version, &version)) {
        return 0u;
    }
    wps_builder_t b;
    if (!wps_builder_init(&b, out, cap)) {
        return 0u;
    }
    const uint8_t *model_name = (const uint8_t *)"AKN-One";
    const uint8_t *model_num = (const uint8_t *)"V1";
    const uint8_t *manuf = (const uint8_t *)"AKN";
    if (wps_tlv_put_u8(&b, WPS_ATTR_VERSION, version) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M1) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_UUID_E, cfg->uuid_e, WPS_UUID_LEN) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_MAC_ADDRESS, cfg->sta_mac, WPS_MAC_LEN) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, nonce_e, WPS_NONCE_LEN) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_PUBLIC_KEY, pub_e, WPS_DH_PUBKEY_LEN) != AKN_OK ||
        wps_tlv_put_u16_be(&b, WPS_ATTR_AUTH_TYPE_FLAGS, 0x0023u) != AKN_OK ||
        wps_tlv_put_u16_be(&b, WPS_ATTR_ENCRYPTION_TYPE_FLAGS, 0x0008u) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_CONN_TYPE_FLAGS, 0x01u) != AKN_OK ||
        wps_tlv_put_u16_be(&b, WPS_ATTR_CONFIG_METHODS, 0x010Cu) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_WPS_STATE, 0x01u) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_MANUFACTURER, manuf, 3u) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_MODEL_NAME, model_name, 7u) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_MODEL_NUMBER, model_num, 2u) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_PRIMARY_DEVICE_TYPE, k_dev_type, 8u) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_RF_BANDS, 0x01u) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_ASSOC_STATE, 0x00u) != AKN_OK ||
        wps_tlv_put_u16_be(&b, WPS_ATTR_DEV_PASSWORD_ID, 0x0000u) != AKN_OK ||
        wps_tlv_put_u16_be(&b, WPS_ATTR_CONFIG_ERROR, 0x0000u) != AKN_OK) {
        return 0u;
    }
    return b.len;
}

static size_t put_authenticator(wps_builder_t *b, const uint8_t authkey[WPS_AUTHKEY_LEN],
                                const uint8_t *prev, size_t prev_len)
{
    uint8_t auth[WPS_AUTHENTICATOR_LEN];
    wps_authenticator(authkey, prev, prev_len, b->buf, b->len, auth);
    if (wps_tlv_put(b, WPS_ATTR_AUTHENTICATOR, auth, sizeof auth) != AKN_OK) {
        return 0u;
    }
    return b->len;
}

size_t wps_air_build_m3(const wps_air_msg_ctx_t *m, const uint8_t *pin, size_t pin_len,
                        uint8_t *out, size_t cap)
{
    if (m == NULL || m->cfg == NULL || m->keys == NULL || pin == NULL || pin_len == 0u ||
        m->pub_e == NULL || m->pub_r == NULL || out == NULL) {
        return 0u;
    }
    uint8_t version = 0u;
    if (!cfg_version_ok(m->cfg->version, &version)) {
        return 0u;
    }
    uint8_t psk1[WPS_PSK_LEN];
    uint8_t psk2[WPS_PSK_LEN];
    if (!akn_wps_derive_psk(m->keys->authkey, pin, pin_len, psk1, psk2)) {
        return 0u;
    }
    uint8_t hash1[WPS_SHA256_LEN];
    uint8_t hash2[WPS_SHA256_LEN];
    if (!wps_hash(m->keys->authkey, m->e_snonce1, psk1, m->pub_e, WPS_DH_PUBKEY_LEN, m->pub_r,
                  WPS_DH_PUBKEY_LEN, hash1) ||
        !wps_hash(m->keys->authkey, m->e_snonce2, psk2, m->pub_e, WPS_DH_PUBKEY_LEN, m->pub_r,
                  WPS_DH_PUBKEY_LEN, hash2)) {
        return 0u;
    }
    wps_builder_t b;
    if (!wps_builder_init(&b, out, cap)) {
        return 0u;
    }
    if (wps_tlv_put_u8(&b, WPS_ATTR_VERSION, version) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M3) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, m->nonce_r, WPS_NONCE_LEN) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_E_HASH1, hash1, sizeof hash1) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_E_HASH2, hash2, sizeof hash2) != AKN_OK) {
        return 0u;
    }
    return put_authenticator(&b, m->keys->authkey, m->prev, m->prev_len);
}

static size_t build_encrypted_message(const wps_air_msg_ctx_t *m, uint8_t msg_type,
                                      const uint8_t *plain_base, size_t plain_base_len,
                                      uint8_t *out, size_t cap)
{
    if (m == NULL || m->cfg == NULL || m->keys == NULL || out == NULL ||
        (m->prev == NULL && m->prev_len > 0u)) {
        return 0u;
    }
    uint8_t version = 0u;
    if (!cfg_version_ok(m->cfg->version, &version)) {
        return 0u;
    }
    uint8_t plain[WPS_AIR_MAX_ENC];
    if (plain_base_len > sizeof plain) {
        return 0u;
    }
    memcpy(plain, plain_base, plain_base_len);
    uint8_t kwa[WPS_KWA_LEN];
    wps_key_wrap_auth(m->keys->keywrapkey, plain, plain_base_len, kwa);
    size_t plain_len = plain_base_len;
    if (plain_len + 4u + sizeof kwa > sizeof plain) {
        return 0u;
    }
    wr_be16(&plain[plain_len], WPS_ATTR_KEY_WRAP_AUTH);
    wr_be16(&plain[plain_len + 2u], WPS_KWA_LEN);
    memcpy(&plain[plain_len + 4u], kwa, sizeof kwa);
    plain_len += 4u + sizeof kwa;

    wps_builder_t b;
    if (!wps_builder_init(&b, out, cap)) {
        return 0u;
    }
    if (wps_tlv_put_u8(&b, WPS_ATTR_VERSION, version) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, msg_type) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, m->nonce_r, WPS_NONCE_LEN) != AKN_OK) {
        return 0u;
    }
    uint8_t enc[WPS_AIR_MAX_ENC];
    size_t enc_len = wps_encrypt_settings(m->keys->keywrapkey, plain, plain_len, enc,
                                          sizeof enc);
    if (enc_len == 0u || wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, enc, enc_len) != AKN_OK) {
        return 0u;
    }
    return put_authenticator(&b, m->keys->authkey, m->prev, m->prev_len);
}

size_t wps_air_build_m5(const wps_air_msg_ctx_t *m, const uint8_t e_snonce1[16],
                        uint8_t *out, size_t cap)
{
    if (m == NULL || e_snonce1 == NULL) {
        return 0u;
    }
    wps_builder_t pb;
    uint8_t plain[64];
    if (!wps_builder_init(&pb, plain, sizeof plain) ||
        wps_tlv_put(&pb, WPS_ATTR_E_SNONCE1, e_snonce1, WPS_SECRET_NONCE_LEN) != AKN_OK) {
        return 0u;
    }
    return build_encrypted_message(m, WPS_MSGTYPE_M5, plain, pb.len, out, cap);
}

size_t wps_air_build_m7(const wps_air_msg_ctx_t *m, const uint8_t e_snonce2[16],
                        uint8_t *out, size_t cap)
{
    if (m == NULL || m->cfg == NULL || e_snonce2 == NULL) {
        return 0u;
    }
    uint8_t plain[512];
    wps_builder_t pb;
    if (!wps_builder_init(&pb, plain, sizeof plain) ||
        wps_tlv_put(&pb, WPS_ATTR_E_SNONCE2, e_snonce2, WPS_SECRET_NONCE_LEN) != AKN_OK) {
        return 0u;
    }
    if (m->cfg->include_m7_settings) {
        if (m->cfg->ssid_len > 0u &&
            wps_tlv_put(&pb, WPS_ATTR_SSID, m->cfg->ssid, m->cfg->ssid_len) != AKN_OK) {
            return 0u;
        }
        if (wps_tlv_put_u16_be(&pb, WPS_ATTR_AUTH_TYPE, cfg_auth(m->cfg->auth_type)) !=
                AKN_OK ||
            wps_tlv_put_u16_be(&pb, WPS_ATTR_ENCR_TYPE, cfg_encr(m->cfg->encr_type)) !=
                AKN_OK) {
            return 0u;
        }
        if (m->cfg->network_key_len > 0u &&
            wps_tlv_put(&pb, WPS_ATTR_NETWORK_KEY, m->cfg->network_key,
                        m->cfg->network_key_len) != AKN_OK) {
            return 0u;
        }
    }
    return build_encrypted_message(m, WPS_MSGTYPE_M7, plain, pb.len, out, cap);
}

static size_t build_simple_wsc(uint8_t msg_type, const uint8_t nonce_e[16],
                               const uint8_t nonce_r[16], const uint16_t *cfg_err,
                               uint8_t *out, size_t cap)
{
    if (nonce_e == NULL || nonce_r == NULL || out == NULL) {
        return 0u;
    }
    wps_builder_t b;
    if (!wps_builder_init(&b, out, cap) ||
        wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0) != AKN_OK ||
        wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, msg_type) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, nonce_e, WPS_NONCE_LEN) != AKN_OK ||
        wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, nonce_r, WPS_NONCE_LEN) != AKN_OK) {
        return 0u;
    }
    if (cfg_err != NULL &&
        wps_tlv_put_u16_be(&b, WPS_ATTR_CONFIG_ERROR, *cfg_err) != AKN_OK) {
        return 0u;
    }
    return b.len;
}

size_t wps_air_build_wsc_ack(const uint8_t nonce_e[16], const uint8_t nonce_r[16],
                             uint8_t *out, size_t cap)
{
    return build_simple_wsc(WPS_MSGTYPE_ACK, nonce_e, nonce_r, NULL, out, cap);
}

size_t wps_air_build_wsc_nack(const uint8_t nonce_e[16], const uint8_t nonce_r[16],
                              uint16_t config_error, uint8_t *out, size_t cap)
{
    return build_simple_wsc(WPS_MSGTYPE_NACK, nonce_e, nonce_r, &config_error, out, cap);
}

size_t wps_air_build_wsc_done(const uint8_t nonce_e[16], const uint8_t nonce_r[16],
                              uint8_t *out, size_t cap)
{
    return build_simple_wsc(WPS_MSGTYPE_DONE, nonce_e, nonce_r, NULL, out, cap);
}

/* --- WSC message parsers ------------------------------------------------ */

akn_err_t wps_air_parse_wsc_msg(const uint8_t *payload, size_t len, wps_air_wsc_t *out)
{
    if (payload == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    wps_attr_list_t list;
    akn_err_t err = wps_tlv_parse(payload, len, &list);
    if (err != AKN_OK) {
        return err;
    }
    if (list.duplicate) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t version = 0u;
    uint8_t msg_type = 0u;
    if (wps_get_u8(payload, &list, WPS_ATTR_VERSION, &version) != AKN_OK ||
        wps_get_u8(payload, &list, WPS_ATTR_MSG_TYPE, &msg_type) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (version != WPS_VERSION_1_0 && version != WPS_VERSION_2_0) {
        return AKN_ERR_INVALID_ARG;
    }
    if (wps_msg_kind_from_type(msg_type) == WPS_MSG_UNKNOWN) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    out->msg_type = msg_type;
    if (wps_get_nonce(payload, &list, WPS_ATTR_ENROLLEE_NONCE, out->nonce_e) == AKN_OK) {
        out->has_nonce_e = true;
    } else if (wps_tlv_has_id(&list, WPS_ATTR_ENROLLEE_NONCE)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (wps_get_nonce(payload, &list, WPS_ATTR_REGISTRAR_NONCE, out->nonce_r) == AKN_OK) {
        out->has_nonce_r = true;
    } else if (wps_tlv_has_id(&list, WPS_ATTR_REGISTRAR_NONCE)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (wps_get_uuid(payload, &list, WPS_ATTR_UUID_R, out->uuid_r) == AKN_OK) {
        out->has_uuid_r = true;
    } else if (wps_tlv_has_id(&list, WPS_ATTR_UUID_R)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (wps_tlv_has_id(&list, WPS_ATTR_PUBLIC_KEY)) {
        const uint8_t *pk = NULL;
        size_t pk_len = 0u;
        if (wps_get_bytes(payload, &list, WPS_ATTR_PUBLIC_KEY, WPS_DH_PUBKEY_LEN, &pk,
                          &pk_len) != AKN_OK ||
            pk_len != WPS_DH_PUBKEY_LEN) {
            return AKN_ERR_INVALID_ARG;
        }
        memcpy(out->pub_r, pk, WPS_DH_PUBKEY_LEN);
        out->has_pub_r = true;
    }
    if (wps_tlv_has_id(&list, WPS_ATTR_R_HASH1)) {
        if (wps_get_fixed(payload, &list, WPS_ATTR_R_HASH1, out->r_hash1,
                          WPS_SHA256_LEN) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        out->has_r_hash1 = true;
    }
    if (wps_tlv_has_id(&list, WPS_ATTR_R_HASH2)) {
        if (wps_get_fixed(payload, &list, WPS_ATTR_R_HASH2, out->r_hash2,
                          WPS_SHA256_LEN) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        out->has_r_hash2 = true;
    }
    if (wps_tlv_has_id(&list, WPS_ATTR_ENCRYPTED_SETTINGS)) {
        const uint8_t *enc = NULL;
        size_t enc_len = 0u;
        if (wps_get_bytes(payload, &list, WPS_ATTR_ENCRYPTED_SETTINGS, WPS_AIR_MAX_ENC,
                          &enc, &enc_len) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        memcpy(out->enc, enc, enc_len);
        out->enc_len = enc_len;
        out->has_enc = true;
    }
    if (wps_tlv_has_id(&list, WPS_ATTR_AUTHENTICATOR)) {
        const wps_attr_t *a = wps_tlv_find(&list, WPS_ATTR_AUTHENTICATOR);
        if (a == NULL || a->len != WPS_AUTHENTICATOR_LEN || a->offset < WPS_TLV_HDR_LEN) {
            return AKN_ERR_INVALID_ARG;
        }
        const uint8_t *auth = wps_tlv_value(payload, a);
        if (auth == NULL) {
            return AKN_ERR_INVALID_ARG;
        }
        memcpy(out->authenticator, auth, WPS_AUTHENTICATOR_LEN);
        out->auth_prefix_len = a->offset - WPS_TLV_HDR_LEN;
        out->has_authenticator = true;
    }
    if (wps_tlv_has_id(&list, WPS_ATTR_CONFIG_ERROR)) {
        if (wps_get_u16_be(payload, &list, WPS_ATTR_CONFIG_ERROR, &out->config_error) !=
            AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        out->has_config_error = true;
    }
    return AKN_OK;
}

static akn_err_t parse_expect(const uint8_t *payload, size_t len, wps_air_wsc_t *out,
                              wps_msg_kind_t want)
{
    akn_err_t err = wps_air_parse_wsc_msg(payload, len, out);
    if (err != AKN_OK) {
        return err;
    }
    return (wps_msg_kind_from_type(out->msg_type) == want) ? AKN_OK : AKN_ERR_INVALID_ARG;
}

akn_err_t wps_air_parse_m2(const uint8_t *payload, size_t len, wps_air_wsc_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = wps_air_parse_wsc_msg(payload, len, out);
    if (err != AKN_OK) {
        return err;
    }
    if (wps_msg_kind_from_type(out->msg_type) != WPS_MSG_M2 &&
        wps_msg_kind_from_type(out->msg_type) != WPS_MSG_M2D) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!out->has_nonce_e || !out->has_nonce_r || !out->has_uuid_r || !out->has_pub_r ||
        !out->has_authenticator) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

akn_err_t wps_air_parse_m4(const uint8_t *payload, size_t len, wps_air_wsc_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = parse_expect(payload, len, out, WPS_MSG_M4);
    if (err != AKN_OK) {
        return err;
    }
    if (!out->has_nonce_e || !out->has_r_hash1 || !out->has_r_hash2 || !out->has_enc ||
        !out->has_authenticator) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

akn_err_t wps_air_parse_m6(const uint8_t *payload, size_t len, wps_air_wsc_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = parse_expect(payload, len, out, WPS_MSG_M6);
    if (err != AKN_OK) {
        return err;
    }
    if (!out->has_nonce_e || !out->has_enc || !out->has_authenticator) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

akn_err_t wps_air_parse_m8(const uint8_t *payload, size_t len, wps_air_wsc_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = parse_expect(payload, len, out, WPS_MSG_M8);
    if (err != AKN_OK) {
        return err;
    }
    if (!out->has_nonce_e || !out->has_enc || !out->has_authenticator) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

akn_err_t wps_air_parse_ack(const uint8_t *payload, size_t len, wps_air_wsc_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = parse_expect(payload, len, out, WPS_MSG_ACK);
    if (err != AKN_OK) {
        return err;
    }
    return (out->has_nonce_e && out->has_nonce_r) ? AKN_OK : AKN_ERR_INVALID_ARG;
}

akn_err_t wps_air_parse_nack(const uint8_t *payload, size_t len, wps_air_wsc_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = parse_expect(payload, len, out, WPS_MSG_NACK);
    if (err != AKN_OK) {
        return err;
    }
    return (out->has_nonce_e && out->has_nonce_r && out->has_config_error) ? AKN_OK
                                                                           : AKN_ERR_INVALID_ARG;
}

akn_err_t wps_air_parse_done(const uint8_t *payload, size_t len, wps_air_wsc_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = parse_expect(payload, len, out, WPS_MSG_DONE);
    if (err != AKN_OK) {
        return err;
    }
    return (out->has_nonce_e && out->has_nonce_r) ? AKN_OK : AKN_ERR_INVALID_ARG;
}

/* --- Encrypted Settings verification and credentials -------------------- */

akn_err_t wps_air_decrypt_settings(const wps_session_keys_t *keys, const uint8_t *enc,
                                   size_t enc_len, uint8_t *plain, size_t cap,
                                   size_t *plain_len)
{
    if (keys == NULL || enc == NULL || plain == NULL || plain_len == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t n = 0u;
    if (!wps_decrypt_settings(keys->keywrapkey, enc, enc_len, plain, cap, &n)) {
        return AKN_ERR_INVALID_ARG;
    }
    wps_attr_list_t list;
    akn_err_t err = wps_tlv_parse(plain, n, &list);
    if (err != AKN_OK || list.duplicate) {
        return AKN_ERR_INVALID_ARG;
    }
    const wps_attr_t *kwa = wps_tlv_find(&list, WPS_ATTR_KEY_WRAP_AUTH);
    if (kwa == NULL || kwa->len != WPS_KWA_LEN || kwa->offset < WPS_TLV_HDR_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    const uint8_t *val = wps_tlv_value(plain, kwa);
    if (val == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t expect[WPS_KWA_LEN];
    wps_key_wrap_auth(keys->keywrapkey, plain, kwa->offset - WPS_TLV_HDR_LEN, expect);
    if (!wps_ct_equal(expect, val, WPS_KWA_LEN)) {
        return AKN_ERR_INVALID_ARG;
    }
    *plain_len = n;
    return AKN_OK;
}

akn_err_t wps_air_parse_credential(const uint8_t *value, size_t len,
                                   wps_air_credential_t *out)
{
    if (value == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    wps_attr_list_t list;
    akn_err_t err = wps_tlv_parse(value, len, &list);
    if (err != AKN_OK || list.duplicate) {
        return AKN_ERR_INVALID_ARG;
    }
    const uint8_t *ssid = NULL;
    size_t ssid_len = 0u;
    if (wps_get_bytes(value, &list, WPS_ATTR_SSID, 32u, &ssid, &ssid_len) != AKN_OK ||
        ssid_len == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    memcpy(out->ssid, ssid, ssid_len);
    out->ssid_len = (uint8_t)ssid_len;
    const uint8_t *key = NULL;
    size_t key_len = 0u;
    if (wps_get_bytes(value, &list, WPS_ATTR_NETWORK_KEY, 64u, &key, &key_len) != AKN_OK ||
        key_len == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    memcpy(out->network_key, key, key_len);
    out->network_key_len = (uint8_t)key_len;
    if (wps_tlv_has_id(&list, WPS_ATTR_AUTH_TYPE)) {
        if (wps_get_u16_be(value, &list, WPS_ATTR_AUTH_TYPE, &out->auth_type) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        out->has_auth_type = true;
    }
    if (wps_tlv_has_id(&list, WPS_ATTR_ENCR_TYPE)) {
        if (wps_get_u16_be(value, &list, WPS_ATTR_ENCR_TYPE, &out->encr_type) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        out->has_encr_type = true;
    }
    if (wps_tlv_has_id(&list, WPS_ATTR_MAC_ADDRESS)) {
        if (wps_get_mac(value, &list, WPS_ATTR_MAC_ADDRESS, out->bssid) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        out->has_bssid = true;
    }
    return AKN_OK;
}

akn_err_t wps_air_extract_credential(const uint8_t *plain, size_t len,
                                     wps_air_credential_t *out)
{
    if (plain == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    wps_attr_list_t list;
    akn_err_t err = wps_tlv_parse(plain, len, &list);
    if (err != AKN_OK || list.duplicate) {
        return AKN_ERR_INVALID_ARG;
    }
    const wps_attr_t *cred = wps_tlv_find(&list, WPS_ATTR_CREDENTIAL);
    if (cred == NULL || cred->len == 0u) {
        return AKN_ERR_NOT_FOUND;
    }
    const uint8_t *val = wps_tlv_value(plain, cred);
    if (val == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    return wps_air_parse_credential(val, cred->len, out);
}

size_t wps_air_build_credential(const wps_air_credential_t *cred, uint8_t *out,
                                size_t cap)
{
    if (cred == NULL || out == NULL || cred->ssid_len == 0u ||
        cred->ssid_len > sizeof cred->ssid || cred->network_key_len == 0u ||
        cred->network_key_len > sizeof cred->network_key) {
        return 0u;
    }
    wps_builder_t b;
    if (!wps_builder_init(&b, out, cap)) {
        return 0u;
    }
    if (wps_tlv_put(&b, WPS_ATTR_SSID, cred->ssid, cred->ssid_len) != AKN_OK) {
        return 0u;
    }
    if (cred->has_bssid &&
        wps_tlv_put(&b, WPS_ATTR_MAC_ADDRESS, cred->bssid, WPS_MAC_LEN) != AKN_OK) {
        return 0u;
    }
    if (cred->has_auth_type &&
        wps_tlv_put_u16_be(&b, WPS_ATTR_AUTH_TYPE, cred->auth_type) != AKN_OK) {
        return 0u;
    }
    if (cred->has_encr_type &&
        wps_tlv_put_u16_be(&b, WPS_ATTR_ENCR_TYPE, cred->encr_type) != AKN_OK) {
        return 0u;
    }
    if (wps_tlv_put(&b, WPS_ATTR_NETWORK_KEY, cred->network_key, cred->network_key_len) !=
        AKN_OK) {
        return 0u;
    }
    return b.len;
}
