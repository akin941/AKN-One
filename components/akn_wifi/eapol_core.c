/*
 * eapol_core.c — pure EAPOL-Key / PMKID dissection and handshake pairing
 * (eapol_core.h, TASKS.md AKN-0009, ADR-0060).
 */
#include "eapol_core.h"

#include <string.h>

#define DOT11_DATA_HDR_LEN 24u
#define DOT11_ADDR_LEN     6u
#define EAPOL_KEY_DESC_RSN 0x02u
#define EAPOL_TYPE_KEY     0x02u

/* Offsets inside an EAPOL-Key body (after the 4-octet EAPOL header). */
#define EAPOL_KEY_OFF_DESC     0u
#define EAPOL_KEY_OFF_INFO     1u
#define EAPOL_KEY_OFF_LENGTH   3u
#define EAPOL_KEY_OFF_REPLAY   5u
#define EAPOL_KEY_OFF_NONCE    13u
#define EAPOL_KEY_OFF_MIC      77u
#define EAPOL_KEY_OFF_DATA_LEN 93u
#define EAPOL_KEY_OFF_DATA     95u

static uint16_t rd_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | (uint16_t)p[1]);
}

static uint64_t rd_be64(const uint8_t *p)
{
    uint64_t v = 0u;
    for (size_t i = 0u; i < 8u; i++) {
        v = (v << 8) | (uint64_t)p[i];
    }
    return v;
}

static eapol_msg_t classify(uint16_t key_info)
{
    if ((key_info & (EAPOL_KEYINFO_ERROR | EAPOL_KEYINFO_REQUEST)) != 0u) {
        return EAPOL_MSG_UNKNOWN;
    }
    const bool install = (key_info & EAPOL_KEYINFO_INSTALL) != 0u;
    const bool ack = (key_info & EAPOL_KEYINFO_ACK) != 0u;
    const bool mic = (key_info & EAPOL_KEYINFO_MIC) != 0u;
    const bool secure = (key_info & EAPOL_KEYINFO_SECURE) != 0u;
    if (ack && !mic && !install && !secure) {
        return EAPOL_MSG_M1;
    }
    if (!ack && mic && !install && !secure) {
        return EAPOL_MSG_M2;
    }
    if (ack && mic && secure) {
        return EAPOL_MSG_M3;
    }
    if (!ack && mic && !install && secure) {
        return EAPOL_MSG_M4;
    }
    return EAPOL_MSG_UNKNOWN;
}

static void find_pmkid(const uint8_t *kd, size_t len, eapol_key_t *out)
{
    size_t off = 0u;
    while (off + 2u <= len) {
        uint8_t tag = kd[off];
        uint8_t elen = kd[off + 1u];
        if (off + 2u + (size_t)elen > len) {
            return; /* runs past Key Data: stop, never over-read */
        }
        if (tag == EAPOL_PMKID_KDE_TAG && elen == EAPOL_PMKID_KDE_LEN) {
            const uint8_t *v = kd + off + 2u;
            if (v[0] == 0x00u && v[1] == 0x0Fu && v[2] == 0xACu && v[3] == EAPOL_PMKID_KDE_TYPE) {
                memcpy(out->pmkid, v + 4u, EAPOL_PMKID_LEN);
                out->has_pmkid = true;
                return;
            }
        }
        off += 2u + (size_t)elen;
    }
}

akn_err_t eapol_parse_frame(const uint8_t *frame, size_t len, eapol_key_t *out)
{
    if (frame == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    if (len < DOT11_DATA_HDR_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    uint16_t fc = (uint16_t)((uint16_t)frame[0] | ((uint16_t)frame[1] << 8));
    uint8_t version = (uint8_t)(fc & 0x3u);
    uint8_t type = (uint8_t)((fc >> 2) & 0x3u);
    uint8_t subtype = (uint8_t)((fc >> 4) & 0xFu);
    bool to_ds = (fc & (1u << 8)) != 0u;
    bool from_ds = (fc & (1u << 9)) != 0u;
    bool protected_frame = (fc & (1u << 14)) != 0u;
    bool order = (fc & (1u << 15)) != 0u;

    if (version != 0u || type != 2u) {
        return AKN_ERR_NOT_FOUND; /* not a data frame (e.g. WPA3/SAE auth) */
    }
    /* Data (0) and QoS Data (8) carry the LLC/SNAP payload. */
    if (subtype != 0x0u && subtype != 0x8u) {
        return AKN_ERR_NOT_FOUND;
    }
    if (protected_frame) {
        return AKN_ERR_NOT_FOUND; /* encrypted payload: unparsable, skip */
    }
    if (to_ds == from_ds) {
        return AKN_ERR_NOT_FOUND; /* ad-hoc/WDS: no unique AP/STA pair */
    }
    size_t hdr_len = DOT11_DATA_HDR_LEN;
    if (subtype == 0x8u) {
        hdr_len += 2u; /* QoS Control */
    }
    if (order) {
        hdr_len += 4u; /* HT Control */
    }
    if (len < hdr_len + EAPOL_LLC_SNAP_LEN + EAPOL_HDR_LEN) {
        return AKN_ERR_INVALID_ARG;
    }

    const uint8_t *llc = frame + hdr_len;
    static const uint8_t k_llc[EAPOL_LLC_SNAP_LEN] = {0xAA, 0xAA, 0x03, 0x00,
                                                     0x00, 0x00, 0x88, 0x8E};
    if (memcmp(llc, k_llc, sizeof k_llc) != 0) {
        return AKN_ERR_NOT_FOUND;
    }

    const uint8_t *eapol = llc + EAPOL_LLC_SNAP_LEN;
    uint8_t eapol_type = eapol[1];
    if (eapol_type != EAPOL_TYPE_KEY) {
        return AKN_ERR_NOT_FOUND;
    }
    size_t body_len = (size_t)rd_be16(eapol + 2u);
    if (body_len < EAPOL_KEY_BODY_MIN) {
        return AKN_ERR_INVALID_ARG;
    }
    if (EAPOL_HDR_LEN + body_len > EAPOL_MAX_LEN) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (hdr_len + EAPOL_LLC_SNAP_LEN + EAPOL_HDR_LEN + body_len > len) {
        return AKN_ERR_INVALID_ARG; /* cut short */
    }

    const uint8_t *body = eapol + EAPOL_HDR_LEN;
    if (body[EAPOL_KEY_OFF_DESC] != EAPOL_KEY_DESC_RSN) {
        return AKN_ERR_NOT_FOUND; /* legacy WPA or another descriptor type */
    }
    size_t key_data_len = (size_t)rd_be16(body + EAPOL_KEY_OFF_DATA_LEN);
    if (EAPOL_KEY_OFF_DATA + key_data_len > body_len) {
        return AKN_ERR_INVALID_ARG;
    }

    out->descriptor_type = body[EAPOL_KEY_OFF_DESC];
    out->key_info = rd_be16(body + EAPOL_KEY_OFF_INFO);
    out->key_length = rd_be16(body + EAPOL_KEY_OFF_LENGTH);
    out->replay_counter = rd_be64(body + EAPOL_KEY_OFF_REPLAY);
    memcpy(out->nonce, body + EAPOL_KEY_OFF_NONCE, EAPOL_NONCE_LEN);
    out->has_mic = (out->key_info & EAPOL_KEYINFO_MIC) != 0u;
    if (out->has_mic) {
        memcpy(out->mic, body + EAPOL_KEY_OFF_MIC, EAPOL_MIC_LEN);
    }
    out->msg = classify(out->key_info);
    if (from_ds) {
        memcpy(out->ap, frame + 10u, DOT11_ADDR_LEN);
        memcpy(out->sta, frame + 4u, DOT11_ADDR_LEN);
    } else {
        memcpy(out->ap, frame + 4u, DOT11_ADDR_LEN);
        memcpy(out->sta, frame + 10u, DOT11_ADDR_LEN);
    }
    out->eapol = eapol;
    out->eapol_len = EAPOL_HDR_LEN + body_len;
    out->key_data = body + EAPOL_KEY_OFF_DATA;
    out->key_data_len = key_data_len;
    if (key_data_len > 0u) {
        find_pmkid(out->key_data, key_data_len, out);
    }
    return AKN_OK;
}

const char *eapol_msg_str(eapol_msg_t msg)
{
    switch (msg) {
        case EAPOL_MSG_M1:
            return "M1";
        case EAPOL_MSG_M2:
            return "M2";
        case EAPOL_MSG_M3:
            return "M3";
        case EAPOL_MSG_M4:
            return "M4";
        case EAPOL_MSG_UNKNOWN:
            return "?";
    }
    return "?";
}

bool eapol_survey_ssid(const wifi_survey_t *survey, const uint8_t bssid[6], uint8_t *ssid,
                       uint8_t *ssid_len)
{
    if (survey == NULL || bssid == NULL || ssid == NULL || ssid_len == NULL) {
        return false;
    }
    const wifi_ap_t *ap = survey_find_ap(survey, bssid);
    if (ap == NULL || !ap->has_aps_fields || ap->hidden || ap->ssid_len == 0u ||
        ap->ssid_len > WIFI_AP_SSID_MAX) {
        return false;
    }
    memcpy(ssid, ap->ssid, ap->ssid_len);
    *ssid_len = ap->ssid_len;
    return true;
}

void eapol_handshake_init(eapol_handshake_t *h)
{
    if (h != NULL) {
        memset(h, 0, sizeof(*h));
    }
}

bool eapol_handshake_add(eapol_handshake_t *h, const eapol_key_t *k)
{
    if (h == NULL || k == NULL || k->msg < EAPOL_MSG_M1 || k->msg > EAPOL_MSG_M4 ||
        k->eapol == NULL || k->eapol_len == 0u || k->eapol_len > EAPOL_MAX_LEN) {
        return false;
    }
    if (h->has_peer &&
        (memcmp(h->ap, k->ap, DOT11_ADDR_LEN) != 0 || memcmp(h->sta, k->sta, DOT11_ADDR_LEN) != 0)) {
        eapol_handshake_init(h);
    }
    if (!h->has_peer) {
        memcpy(h->ap, k->ap, DOT11_ADDR_LEN);
        memcpy(h->sta, k->sta, DOT11_ADDR_LEN);
        h->has_peer = true;
    }
    eapol_slot_t *slot = &h->m[(size_t)k->msg - 1u];
    memset(slot, 0, sizeof(*slot));
    slot->have = true;
    memcpy(slot->nonce, k->nonce, EAPOL_NONCE_LEN);
    if (k->has_mic) {
        memcpy(slot->mic, k->mic, EAPOL_MIC_LEN);
    }
    memcpy(slot->eapol, k->eapol, k->eapol_len);
    slot->eapol_len = (uint16_t)k->eapol_len;
    return true;
}

static bool pair_ready(const eapol_handshake_t *h, size_t anonce_slot, size_t eapol_slot,
                       eapol_pair_t *out, uint8_t message_pair)
{
    if (!h->m[anonce_slot].have || !h->m[eapol_slot].have) {
        return false;
    }
    out->message_pair = message_pair;
    memcpy(out->ap, h->ap, DOT11_ADDR_LEN);
    memcpy(out->sta, h->sta, DOT11_ADDR_LEN);
    memcpy(out->anonce, h->m[anonce_slot].nonce, EAPOL_NONCE_LEN);
    memcpy(out->mic, h->m[eapol_slot].mic, EAPOL_MIC_LEN);
    memcpy(out->eapol, h->m[eapol_slot].eapol, h->m[eapol_slot].eapol_len);
    out->eapol_len = h->m[eapol_slot].eapol_len;
    return true;
}

bool eapol_handshake_ready(const eapol_handshake_t *h)
{
    if (h == NULL || !h->has_peer) {
        return false;
    }
    return (h->m[0].have && h->m[1].have) || (h->m[3].have && (h->m[0].have || h->m[2].have)) ||
           (h->m[2].have && h->m[1].have);
}

bool eapol_handshake_export(const eapol_handshake_t *h, eapol_pair_t *out)
{
    if (h == NULL || out == NULL || !h->has_peer) {
        return false;
    }
    /* Hashcat message_pair values: 00 M1+M2, 01 M1+M4, 02 M2+M3, 03 M3+M4.
     * ANonce is always from M1 or M3; MIC/EAPOL from M2 or M4. */
    if (pair_ready(h, 0u, 1u, out, 0u)) {
        return true;
    }
    if (pair_ready(h, 0u, 3u, out, 1u)) {
        return true;
    }
    if (pair_ready(h, 2u, 1u, out, 2u)) {
        return true;
    }
    if (pair_ready(h, 2u, 3u, out, 3u)) {
        return true;
    }
    return false;
}
