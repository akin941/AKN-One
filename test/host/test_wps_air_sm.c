/*
 * test_wps_air_sm.c — bounded WPS on-air state machine (wps_air_core.h,
 * TASKS.md AKN-0028, ADR-0081): full M1-M8 exchange against an in-test fake
 * registrar (auth/assoc/EAPOL/EAP + WSC messages), split-PIN HALF_FOUND,
 * wrong-PIN failure, NACK/EAP-Failure/AP-locked, timeout/retries, TX failure,
 * stop, malformed-frame rejection and wps_pin feedback mapping. Host-only.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "wps_air_core.h"
#include "wps_crypto.h"
#include "wps_dh.h"
#include "wps_pin.h"

void setUp(void) {}
void tearDown(void) {}

#define CAP_N 32

static const uint8_t k_bssid[6] = {0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u};
static const uint8_t k_sta[6] = {0x02u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu};

typedef struct {
    uint32_t counter;
} test_rng_t;

static bool test_rng(void *ctx, uint8_t *out, size_t len)
{
    test_rng_t *r = (test_rng_t *)ctx;
    r->counter++;
    for (size_t i = 0u; i < len; i++) {
        out[i] = (uint8_t)((i * 37u + r->counter * 11u + 0x21u) & 0xFFu);
    }
    if (len > 0u) {
        /* Keep the DH scalar in [2, p-2] and >= 1024 bits. */
        out[0] = (uint8_t)(0x40u + (r->counter & 0x0Fu));
    }
    return true;
}

typedef struct {
    uint8_t bssid[6];
    uint8_t sta[6];
    uint8_t ssid[32];
    uint8_t ssid_len;
    uint8_t pin[9]; /* real AP PIN */
    uint8_t priv[WPS_DH_PRIV_LEN];
    uint8_t pub[WPS_DH_PUBKEY_LEN];
    uint8_t nonce_r[16];
    uint8_t uuid_r[16];
    uint8_t nonce_e[16];
    uint8_t pub_e[WPS_DH_PUBKEY_LEN];
    wps_session_keys_t keys;
    uint8_t psk1[16];
    uint8_t psk2[16];
    uint8_t e_hash1[32];
    uint8_t e_hash2[32];
    uint8_t r_snonce1[16];
    uint8_t r_snonce2[16];
    uint8_t r_hash1[32];
    uint8_t r_hash2[32];
    uint8_t last_msg[WPS_AIR_LAST_MSG_MAX];
    size_t last_msg_len;
    uint8_t eap_id;
    uint8_t reg_seq;
    /* knobs */
    bool nack_after_m3;
    uint16_t nack_error;
    bool nack_after_m5;
    uint16_t nack5_error;
    bool eap_failure_after_identity;
    bool tx_fail;
    bool m4_r_hash_always_real; /* use real PIN PSK (default true) */
    /* capture ring */
    uint8_t cap[CAP_N][WPS_AIR_MAX_FRAME];
    size_t cap_len[CAP_N];
    int cap_head;
    int cap_tail;
    int m1_seen;
    int m3_seen;
    int m5_seen;
    int m7_seen;
    int done_seen;
} fake_ap_t;

static akn_err_t test_tx(void *ctx, const uint8_t *frame, size_t len)
{
    fake_ap_t *ap = (fake_ap_t *)ctx;
    if (ap->tx_fail) {
        return AKN_ERR_IO;
    }
    if (len > sizeof ap->cap[0]) {
        return AKN_ERR_NO_SPACE;
    }
    memcpy(ap->cap[ap->cap_head], frame, len);
    ap->cap_len[ap->cap_head] = len;
    ap->cap_head = (ap->cap_head + 1) % CAP_N;
    if (ap->cap_head == ap->cap_tail) {
        ap->cap_tail = (ap->cap_tail + 1) % CAP_N;
    }
    return AKN_OK;
}

static bool pop_frame(fake_ap_t *ap, uint8_t *out, size_t *len)
{
    if (ap->cap_tail == ap->cap_head) {
        return false;
    }
    size_t n = ap->cap_len[ap->cap_tail];
    memcpy(out, ap->cap[ap->cap_tail], n);
    *len = n;
    ap->cap_tail = (ap->cap_tail + 1) % CAP_N;
    return true;
}

static void setup_ap(fake_ap_t *ap, const uint8_t *ssid, size_t ssid_len, const char *pin)
{
    memset(ap, 0, sizeof(*ap));
    memcpy(ap->bssid, k_bssid, 6u);
    memcpy(ap->sta, k_sta, 6u);
    memcpy(ap->ssid, ssid, ssid_len);
    ap->ssid_len = (uint8_t)ssid_len;
    memcpy(ap->pin, pin, 8u);
    for (size_t i = 0u; i < 16u; i++) {
        ap->nonce_r[i] = (uint8_t)(0x60u + i);
        ap->uuid_r[i] = (uint8_t)(0x80u + i);
    }
    ap->eap_id = 1u;
    ap->reg_seq = 0x10u;
    test_rng_t r = {0x100u};
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_generate_keypair(test_rng, &r, ap->priv, ap->pub));
    for (size_t i = 0u; i < 16u; i++) {
        ap->r_snonce1[i] = (uint8_t)(0x91u + i);
        ap->r_snonce2[i] = (uint8_t)(0xA1u + i);
    }
}

static size_t ap_data_frame(const uint8_t *eapol, size_t eapol_len, uint8_t *out, size_t cap)
{
    static const uint8_t snap[8] = {0xAAu, 0xAAu, 0x03u, 0x00u,
                                    0x00u, 0x00u, 0x88u, 0x8Eu};
    if (cap < 24u + 8u + eapol_len) {
        return 0u;
    }
    memset(out, 0, 24u);
    out[0] = 0x08u;
    out[1] = 0x02u;
    memcpy(&out[4], k_sta, 6u);
    memcpy(&out[10], k_bssid, 6u);
    memcpy(&out[16], k_bssid, 6u);
    memcpy(&out[24], snap, 8u);
    memcpy(&out[32], eapol, eapol_len);
    return 32u + eapol_len;
}

static void ap_send_raw(wps_air_t *air, fake_ap_t *ap, const uint8_t *frame, size_t len,
                        uint64_t now)
{
    (void)ap;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_on_rx(air, frame, len, now));
}

static void ap_send_auth_resp(wps_air_t *air, fake_ap_t *ap, uint16_t status, uint64_t now)
{
    uint8_t frame[30];
    memset(frame, 0, sizeof frame);
    frame[0] = 0xB0u;
    memcpy(&frame[4], k_sta, 6u);
    memcpy(&frame[10], k_bssid, 6u);
    memcpy(&frame[16], k_bssid, 6u);
    frame[26] = 0x02u;
    frame[28] = (uint8_t)(status & 0xFFu);
    frame[29] = (uint8_t)(status >> 8);
    ap_send_raw(air, ap, frame, sizeof frame, now);
}

static void ap_send_assoc_resp(wps_air_t *air, fake_ap_t *ap, uint16_t status, uint64_t now)
{
    uint8_t frame[30];
    memset(frame, 0, sizeof frame);
    frame[0] = 0x10u;
    memcpy(&frame[4], k_sta, 6u);
    memcpy(&frame[10], k_bssid, 6u);
    memcpy(&frame[16], k_bssid, 6u);
    frame[24] = 0x31u; /* capability */
    frame[25] = 0x04u;
    frame[26] = (uint8_t)(status & 0xFFu);
    frame[27] = (uint8_t)(status >> 8);
    frame[28] = 0x01u; /* AID */
    frame[29] = 0xC0u;
    ap_send_raw(air, ap, frame, sizeof frame, now);
}

static void ap_send_eapol(wps_air_t *air, fake_ap_t *ap, const uint8_t *eapol,
                          size_t eapol_len, uint64_t now)
{
    uint8_t frame[WPS_AIR_MAX_FRAME];
    size_t n = ap_data_frame(eapol, eapol_len, frame, sizeof frame);
    TEST_ASSERT_GREATER_THAN_UINT(0u, n);
    ap_send_raw(air, ap, frame, n, now);
}

static void ap_send_identity_req(wps_air_t *air, fake_ap_t *ap, uint64_t now)
{
    uint8_t eapol[16];
    size_t n = wps_air_build_eap_identity(ap->eap_id, NULL, 0u, eapol, sizeof eapol);
    eapol[4] = WPS_EAP_CODE_REQUEST;
    ap_send_eapol(air, ap, eapol, n, now);
}

static void ap_send_expanded(wps_air_t *air, fake_ap_t *ap, uint8_t opcode,
                             const uint8_t *wsc, size_t wsc_len, uint64_t now)
{
    ap->eap_id++;
    uint8_t eapol[WPS_AIR_MAX_FRAME];
    size_t n = wps_air_build_eap_expanded(WPS_EAP_CODE_REQUEST, ap->eap_id, opcode, wsc,
                                          wsc_len, eapol, sizeof eapol);
    TEST_ASSERT_GREATER_THAN_UINT(0u, n);
    ap_send_eapol(air, ap, eapol, n, now);
}

static void ap_send_failure(wps_air_t *air, fake_ap_t *ap, uint64_t now)
{
    uint8_t eapol[8];
    size_t n = wps_air_build_eap_failure(ap->eap_id, eapol, sizeof eapol);
    ap_send_eapol(air, ap, eapol, n, now);
}

static void ap_send_nack(wps_air_t *air, fake_ap_t *ap, uint16_t cfg_error, uint64_t now)
{
    uint8_t wsc[128];
    size_t n = wps_air_build_wsc_nack(ap->nonce_e, ap->nonce_r, cfg_error, wsc, sizeof wsc);
    TEST_ASSERT_GREATER_THAN_UINT(0u, n);
    ap_send_expanded(air, ap, WPS_WSC_OPCODE_NACK, wsc, n, now);
}

/* Parse a STA -> AP data frame (ToDS=1) and return the EAPOL packet view. */
static bool sta_eapol_view(const uint8_t *frame, size_t len, const uint8_t **eapol,
                           size_t *eapol_len)
{
    if (len < 24u + 8u + 4u || frame[0] != 0x08u || (frame[1] & 0x03u) != 0x01u) {
        return false;
    }
    if (memcmp(&frame[4], k_bssid, 6u) != 0 || memcmp(&frame[10], k_sta, 6u) != 0 ||
        memcmp(&frame[16], k_bssid, 6u) != 0) {
        return false;
    }
    static const uint8_t snap[8] = {0xAAu, 0xAAu, 0x03u, 0x00u,
                                    0x00u, 0x00u, 0x88u, 0x8Eu};
    if (memcmp(&frame[24], snap, 8u) != 0) {
        return false;
    }
    *eapol = &frame[32];
    *eapol_len = len - 32u;
    return true;
}

static size_t append_auth(uint8_t *buf, size_t len, size_t cap, const uint8_t *prev,
                          size_t prev_len, const uint8_t authkey[32])
{
    uint8_t auth[WPS_AUTHENTICATOR_LEN];
    wps_authenticator(authkey, prev, prev_len, buf, len, auth);
    wps_builder_t b;
    if (!wps_builder_init(&b, buf, cap)) {
        return 0u;
    }
    b.len = len;
    if (wps_tlv_put(&b, WPS_ATTR_AUTHENTICATOR, auth, sizeof auth) != AKN_OK) {
        return 0u;
    }
    return b.len;
}

static size_t ap_encrypt_plain(fake_ap_t *ap, const uint8_t *plain, size_t plain_len,
                               uint8_t *out, size_t cap)
{
    if (plain_len + 12u > 480u) {
        return 0u;
    }
    uint8_t buf[512];
    memcpy(buf, plain, plain_len);
    uint8_t kwa[WPS_KWA_LEN];
    wps_key_wrap_auth(ap->keys.keywrapkey, plain, plain_len, kwa);
    buf[plain_len] = 0x10u;      /* ATTR_KEY_WRAP_AUTH 0x101E */
    buf[plain_len + 1u] = 0x1Eu;
    buf[plain_len + 2u] = 0x00u;
    buf[plain_len + 3u] = 0x08u;
    memcpy(&buf[plain_len + 4u], kwa, WPS_KWA_LEN);
    return wps_encrypt_settings(ap->keys.keywrapkey, buf, plain_len + 12u, out, cap);
}

static bool ap_get_setting_nonce(fake_ap_t *ap, const uint8_t *enc, size_t enc_len,
                                 uint16_t attr, uint8_t out[16])
{
    uint8_t plain[512];
    size_t plen = 0u;
    if (wps_air_decrypt_settings(&ap->keys, enc, enc_len, plain, sizeof plain, &plen) !=
        AKN_OK) {
        return false;
    }
    wps_attr_list_t list;
    if (wps_tlv_parse(plain, plen, &list) != AKN_OK || list.duplicate) {
        return false;
    }
    return wps_get_nonce(plain, &list, attr, out) == AKN_OK;
}

static void ap_store_last(fake_ap_t *ap, const uint8_t *msg, size_t len)
{
    TEST_ASSERT_LESS_OR_EQUAL_UINT(sizeof ap->last_msg, len);
    memcpy(ap->last_msg, msg, len);
    ap->last_msg_len = len;
}

static void ap_handle_m1(fake_ap_t *ap, wps_air_t *air, const uint8_t *payload,
                         size_t len, uint64_t now)
{
    ap->m1_seen++;
    wps_air_wsc_t w;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(payload, len, &w));
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M1, w.msg_type);
    TEST_ASSERT_TRUE(w.has_nonce_e && w.has_pub_r);
    memcpy(ap->nonce_e, w.nonce_e, 16u);
    memcpy(ap->pub_e, w.pub_r, WPS_DH_PUBKEY_LEN);
    uint8_t shared[WPS_DH_SHARED_LEN];
    TEST_ASSERT_EQUAL(AKN_OK, wps_dh_compute_shared(ap->priv, ap->pub_e, shared));
    TEST_ASSERT_TRUE(akn_wps_derive_keys(shared, ap->nonce_e, ap->sta, ap->nonce_r, &ap->keys));
    memset(shared, 0, sizeof shared);
    TEST_ASSERT_TRUE(akn_wps_derive_psk(ap->keys.authkey, ap->pin, 8u, ap->psk1, ap->psk2));

    uint8_t m2[512];
    wps_builder_t b;
    TEST_ASSERT_TRUE(wps_builder_init(&b, m2, sizeof m2));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M2));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, ap->nonce_e, 16u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, ap->nonce_r, 16u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_UUID_R, ap->uuid_r, 16u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_PUBLIC_KEY, ap->pub,
                                          WPS_DH_PUBKEY_LEN));
    size_t total = append_auth(m2, b.len, sizeof m2, payload, len, ap->keys.authkey);
    TEST_ASSERT_GREATER_THAN_UINT(0u, total);
    ap_store_last(ap, m2, total);
    ap_send_expanded(air, ap, WPS_WSC_OPCODE_MSG, m2, total, now);
}

static void ap_handle_m3(fake_ap_t *ap, wps_air_t *air, const uint8_t *payload,
                         size_t len, uint64_t now)
{
    ap->m3_seen++;
    wps_air_wsc_t w;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(payload, len, &w));
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M3, w.msg_type);
    uint8_t expect[8];
    wps_authenticator(ap->keys.authkey, ap->last_msg, ap->last_msg_len, payload,
                      w.auth_prefix_len, expect);
    TEST_ASSERT_EQUAL_MEMORY(expect, w.authenticator, 8u);
    wps_attr_list_t list;
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_parse(payload, len, &list));
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_fixed(payload, &list, WPS_ATTR_E_HASH1, ap->e_hash1,
                                            32u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_fixed(payload, &list, WPS_ATTR_E_HASH2, ap->e_hash2,
                                            32u));
    if (ap->nack_after_m3) {
        ap_send_nack(air, ap, ap->nack_error, now);
        return;
    }
    TEST_ASSERT_TRUE(wps_hash(ap->keys.authkey, ap->r_snonce1, ap->psk1, ap->pub_e,
                              WPS_DH_PUBKEY_LEN, ap->pub, WPS_DH_PUBKEY_LEN, ap->r_hash1));
    TEST_ASSERT_TRUE(wps_hash(ap->keys.authkey, ap->r_snonce2, ap->psk2, ap->pub_e,
                              WPS_DH_PUBKEY_LEN, ap->pub, WPS_DH_PUBKEY_LEN, ap->r_hash2));
    uint8_t plain[64];
    wps_builder_t pb;
    TEST_ASSERT_TRUE(wps_builder_init(&pb, plain, sizeof plain));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&pb, WPS_ATTR_R_SNONCE1, ap->r_snonce1, 16u));
    uint8_t enc[128];
    size_t enc_len = ap_encrypt_plain(ap, plain, pb.len, enc, sizeof enc);
    TEST_ASSERT_GREATER_THAN_UINT(0u, enc_len);

    uint8_t m4[512];
    wps_builder_t b;
    TEST_ASSERT_TRUE(wps_builder_init(&b, m4, sizeof m4));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M4));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, ap->nonce_e, 16u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_R_HASH1, ap->r_hash1, 32u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_R_HASH2, ap->r_hash2, 32u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, enc, enc_len));
    size_t total = append_auth(m4, b.len, sizeof m4, payload, len, ap->keys.authkey);
    TEST_ASSERT_GREATER_THAN_UINT(0u, total);
    ap_store_last(ap, m4, total);
    ap_send_expanded(air, ap, WPS_WSC_OPCODE_MSG, m4, total, now);
}

static void ap_handle_m5(fake_ap_t *ap, wps_air_t *air, const uint8_t *payload,
                         size_t len, uint64_t now)
{
    ap->m5_seen++;
    wps_air_wsc_t w;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(payload, len, &w));
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M5, w.msg_type);
    uint8_t expect[8];
    wps_authenticator(ap->keys.authkey, ap->last_msg, ap->last_msg_len, payload,
                      w.auth_prefix_len, expect);
    TEST_ASSERT_EQUAL_MEMORY(expect, w.authenticator, 8u);
    uint8_t e_snonce1[16];
    TEST_ASSERT_TRUE(ap_get_setting_nonce(ap, w.enc, w.enc_len, WPS_ATTR_E_SNONCE1,
                                          e_snonce1));
    uint8_t calc[32];
    TEST_ASSERT_TRUE(wps_hash(ap->keys.authkey, e_snonce1, ap->psk1, ap->pub_e,
                              WPS_DH_PUBKEY_LEN, ap->pub, WPS_DH_PUBKEY_LEN, calc));
    if (!wps_ct_equal(calc, ap->e_hash1, 32u)) {
        ap_send_nack(air, ap, 18u, now);
        return;
    }
    if (ap->nack_after_m5) {
        ap_send_nack(air, ap, ap->nack5_error, now);
        return;
    }
    uint8_t plain[64];
    wps_builder_t pb;
    TEST_ASSERT_TRUE(wps_builder_init(&pb, plain, sizeof plain));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&pb, WPS_ATTR_R_SNONCE2, ap->r_snonce2, 16u));
    uint8_t enc[128];
    size_t enc_len = ap_encrypt_plain(ap, plain, pb.len, enc, sizeof enc);
    TEST_ASSERT_GREATER_THAN_UINT(0u, enc_len);

    uint8_t m6[512];
    wps_builder_t b;
    TEST_ASSERT_TRUE(wps_builder_init(&b, m6, sizeof m6));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M6));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, ap->nonce_e, 16u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, enc, enc_len));
    size_t total = append_auth(m6, b.len, sizeof m6, payload, len, ap->keys.authkey);
    TEST_ASSERT_GREATER_THAN_UINT(0u, total);
    ap_store_last(ap, m6, total);
    ap_send_expanded(air, ap, WPS_WSC_OPCODE_MSG, m6, total, now);
}

static void ap_handle_m7(fake_ap_t *ap, wps_air_t *air, const uint8_t *payload,
                         size_t len, uint64_t now)
{
    ap->m7_seen++;
    wps_air_wsc_t w;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(payload, len, &w));
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M7, w.msg_type);
    uint8_t expect[8];
    wps_authenticator(ap->keys.authkey, ap->last_msg, ap->last_msg_len, payload,
                      w.auth_prefix_len, expect);
    TEST_ASSERT_EQUAL_MEMORY(expect, w.authenticator, 8u);
    uint8_t e_snonce2[16];
    TEST_ASSERT_TRUE(ap_get_setting_nonce(ap, w.enc, w.enc_len, WPS_ATTR_E_SNONCE2,
                                          e_snonce2));
    uint8_t calc[32];
    TEST_ASSERT_TRUE(wps_hash(ap->keys.authkey, e_snonce2, ap->psk2, ap->pub_e,
                              WPS_DH_PUBKEY_LEN, ap->pub, WPS_DH_PUBKEY_LEN, calc));
    if (!wps_ct_equal(calc, ap->e_hash2, 32u)) {
        ap_send_nack(air, ap, 18u, now);
        return;
    }
    wps_air_credential_t cred;
    memset(&cred, 0, sizeof cred);
    memcpy(cred.ssid, ap->ssid, ap->ssid_len);
    cred.ssid_len = ap->ssid_len;
    memcpy(cred.network_key, "super-secret-key-1234", 21u);
    cred.network_key_len = 21u;
    cred.auth_type = 0x0020u;
    cred.has_auth_type = true;
    cred.encr_type = 0x0008u;
    cred.has_encr_type = true;
    memcpy(cred.bssid, ap->bssid, 6u);
    cred.has_bssid = true;
    uint8_t cval[128];
    size_t cn = wps_air_build_credential(&cred, cval, sizeof cval);
    TEST_ASSERT_GREATER_THAN_UINT(0u, cn);
    uint8_t plain[192];
    wps_builder_t pb;
    TEST_ASSERT_TRUE(wps_builder_init(&pb, plain, sizeof plain));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&pb, WPS_ATTR_CREDENTIAL, cval, cn));
    uint8_t enc[256];
    size_t enc_len = ap_encrypt_plain(ap, plain, pb.len, enc, sizeof enc);
    TEST_ASSERT_GREATER_THAN_UINT(0u, enc_len);

    uint8_t m8[512];
    wps_builder_t b;
    TEST_ASSERT_TRUE(wps_builder_init(&b, m8, sizeof m8));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M8));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, ap->nonce_e, 16u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, enc, enc_len));
    size_t total = append_auth(m8, b.len, sizeof m8, payload, len, ap->keys.authkey);
    TEST_ASSERT_GREATER_THAN_UINT(0u, total);
    ap_store_last(ap, m8, total);
    ap_send_expanded(air, ap, WPS_WSC_OPCODE_MSG, m8, total, now);
}

static void ap_handle_frame(fake_ap_t *ap, wps_air_t *air, const uint8_t *frame,
                            size_t len, uint64_t now)
{
    if (len >= 24u && frame[0] == 0xB0u) {
        ap_send_auth_resp(air, ap, 0u, now);
        return;
    }
    if (len >= 24u && frame[0] == 0x00u && frame[1] == 0x00u) {
        /* Assoc request: verify SSID IE + WSC IE presence. */
        static const uint8_t wsc_ie[16] = {0xDDu, 0x0Eu, 0x00u, 0x50u, 0xF2u, 0x04u,
                                           0x10u, 0x4Au, 0x00u, 0x01u, 0x10u, 0x10u,
                                           0x3Au, 0x00u, 0x01u, 0x02u};
        bool found_wsc = false;
        bool found_ssid = false;
        size_t off = 28u;
        while (off + 2u <= len) {
            uint8_t id = frame[off];
            uint8_t ilen = frame[off + 1u];
            if (off + 2u + ilen > len) {
                break;
            }
            if (id == 0u && ilen == ap->ssid_len &&
                memcmp(&frame[off + 2u], ap->ssid, ilen) == 0) {
                found_ssid = true;
            }
            if (id == 0xDDu && ilen == 14u &&
                memcmp(&frame[off], wsc_ie, 16u) == 0) {
                found_wsc = true;
            }
            off += 2u + ilen;
        }
        TEST_ASSERT_TRUE(found_ssid);
        TEST_ASSERT_TRUE(found_wsc);
        ap_send_assoc_resp(air, ap, 0u, now);
        return;
    }
    const uint8_t *eapol = NULL;
    size_t eapol_len = 0u;
    if (!sta_eapol_view(frame, len, &eapol, &eapol_len)) {
        return;
    }
    if (eapol[1] == WPS_DOT1X_TYPE_START) {
        if (ap->eap_failure_after_identity) {
            ap_send_failure(air, ap, now);
        } else {
            ap_send_identity_req(air, ap, now);
        }
        return;
    }
    if (eapol[1] != WPS_DOT1X_TYPE_EAP || eapol_len < 8u) {
        return;
    }
    const uint8_t *eap = &eapol[4];
    if (eap[0] != WPS_EAP_CODE_RESPONSE) {
        return;
    }
    if (eap[4] == WPS_EAP_TYPE_IDENTITY) {
        if (ap->eap_failure_after_identity) {
            ap_send_failure(air, ap, now);
        } else {
            ap_send_expanded(air, ap, WPS_WSC_OPCODE_START, NULL, 0u, now);
        }
        return;
    }
    if (eap[4] != WPS_EAP_TYPE_EXPANDED || eapol_len < 4u + 13u) {
        return;
    }
    uint8_t opcode = eap[12];
    const uint8_t *wsc = &eap[13];
    size_t wsc_len = eapol_len - 4u - 13u;
    if (opcode == WPS_WSC_OPCODE_DONE) {
        ap->done_seen++;
        return;
    }
    if (opcode != WPS_WSC_OPCODE_MSG) {
        return;
    }
    wps_attr_list_t list;
    if (wps_tlv_parse(wsc, wsc_len, &list) != AKN_OK) {
        return;
    }
    uint8_t type = 0u;
    if (wps_get_u8(wsc, &list, WPS_ATTR_MSG_TYPE, &type) != AKN_OK) {
        return;
    }
    switch (type) {
        case WPS_MSGTYPE_M1:
            ap_handle_m1(ap, air, wsc, wsc_len, now);
            break;
        case WPS_MSGTYPE_M3:
            ap_handle_m3(ap, air, wsc, wsc_len, now);
            break;
        case WPS_MSGTYPE_M5:
            ap_handle_m5(ap, air, wsc, wsc_len, now);
            break;
        case WPS_MSGTYPE_M7:
            ap_handle_m7(ap, air, wsc, wsc_len, now);
            break;
        default:
            break;
    }
}

static void pump(wps_air_t *air, fake_ap_t *ap, uint64_t *now, int max_frames)
{
    for (int i = 0; i < max_frames; i++) {
        uint8_t frame[WPS_AIR_MAX_FRAME];
        size_t len = 0u;
        if (!pop_frame(ap, frame, &len)) {
            break;
        }
        *now += 1000u;
        ap_handle_frame(ap, air, frame, len, *now);
    }
}

static wps_air_cfg_t make_air_cfg(bool first_half_only)
{
    wps_air_cfg_t cfg;
    wps_air_cfg_default(&cfg, k_bssid, k_sta, (const uint8_t *)"AKN-Lab", 7u);
    for (size_t i = 0u; i < 16u; i++) {
        cfg.uuid_e[i] = (uint8_t)(0x30u + i);
    }
    cfg.first_half_only = first_half_only;
    return cfg;
}

static void test_full_exchange_success(void)
{
    fake_ap_t ap;
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    wps_air_cfg_t cfg = make_air_cfg(false);
    wps_air_t air;
    wps_air_init(&air);
    test_rng_t rng = {0u};
    uint64_t now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng,
                                            test_tx, &ap));
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_AUTH, air.state);
    TEST_ASSERT_FALSE(wps_air_terminal(&air));
    TEST_ASSERT_EQUAL_UINT32(1u, air.tx_frames);
    /* Start while active is refused. */
    TEST_ASSERT_EQUAL(AKN_ERR_STATE,
                      wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng, test_tx,
                                    &ap));
    pump(&air, &ap, &now, 80);
    wps_air_report_t rep;
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_SUCCESS, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_DONE, rep.state);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_NONE, rep.reason);
    TEST_ASSERT_EQUAL_STRING("12345670", (const char *)rep.pin);
    TEST_ASSERT_EQUAL_STRING("AKN-Lab", (const char *)rep.ssid);
    TEST_ASSERT_EQUAL_UINT8(7u, rep.ssid_len);
    TEST_ASSERT_EQUAL_STRING("super-secret-key-1234", (const char *)rep.psk);
    TEST_ASSERT_EQUAL_UINT8(21u, rep.psk_len);
    TEST_ASSERT_EQUAL_HEX16(0x0020u, rep.auth_type);
    TEST_ASSERT_EQUAL_HEX16(0x0008u, rep.encr_type);
    TEST_ASSERT_EQUAL_INT(1, ap.m1_seen);
    TEST_ASSERT_EQUAL_INT(1, ap.m3_seen);
    TEST_ASSERT_EQUAL_INT(1, ap.m5_seen);
    TEST_ASSERT_EQUAL_INT(1, ap.m7_seen);
    TEST_ASSERT_EQUAL_INT(1, ap.done_seen);
    TEST_ASSERT_TRUE(rep.tx_frames >= 8u);
    TEST_ASSERT_TRUE(rep.rx_frames >= 7u);
    TEST_ASSERT_EQUAL_UINT32(0u, rep.rx_bad);
    TEST_ASSERT_TRUE(wps_air_terminal(&air));
    TEST_ASSERT_NOT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_tick(&air, now + 1000000u));
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_DONE, air.state);
    wps_air_report(NULL, &rep);
    wps_air_report(&air, NULL);
}

static void test_split_pin_half_found_and_wrong(void)
{
    fake_ap_t ap;
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    wps_air_cfg_t cfg = make_air_cfg(true);
    wps_air_t air;
    wps_air_init(&air);
    test_rng_t rng = {0u};
    uint64_t now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng,
                                            test_tx, &ap));
    pump(&air, &ap, &now, 80);
    wps_air_report_t rep;
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_HALF_FOUND, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_DONE, rep.state);
    TEST_ASSERT_EQUAL_UINT8(0u, rep.pin[0]);
    TEST_ASSERT_EQUAL_UINT8(0u, rep.psk_len);
    TEST_ASSERT_EQUAL_INT(0, ap.m5_seen);
    wps_send_result_t sr = WPS_SEND_ERROR;
    bool lock = true;
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_HALF_FOUND, sr);
    TEST_ASSERT_FALSE(lock);

    /* Wrong first half: the fake registrar's R-Hash1 uses the real PIN, so
     * the enrollee's PSK1 check fails at M4. */
    fake_ap_t ap2;
    setup_ap(&ap2, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    wps_air_t air2;
    wps_air_init(&air2);
    test_rng_t rng2 = {0u};
    now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air2, &cfg, "00000000", now, test_rng, &rng2,
                                            test_tx, &ap2));
    pump(&air2, &ap2, &now, 80);
    wps_air_report(&air2, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_PIN_FAILED, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_R_HASH_MISMATCH, rep.reason);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_FAILED, rep.state);
    TEST_ASSERT_EQUAL_UINT8(0u, rep.pin[0]);
    TEST_ASSERT_EQUAL_UINT8(0u, rep.psk_len);
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_FAILED, sr);
    TEST_ASSERT_FALSE(lock);
}

static void test_second_half_wrong(void)
{
    char pin2[WPS_PIN_LEN + 1u];
    TEST_ASSERT_EQUAL(AKN_OK, wps_pin_candidate_second(1234u, 1u, pin2));
    fake_ap_t ap;
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    wps_air_cfg_t cfg = make_air_cfg(false);
    wps_air_t air;
    wps_air_init(&air);
    test_rng_t rng = {0u};
    uint64_t now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, pin2, now, test_rng, &rng,
                                            test_tx, &ap));
    pump(&air, &ap, &now, 100);
    wps_air_report_t rep;
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_PIN_FAILED, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_R_HASH_MISMATCH, rep.reason);
    TEST_ASSERT_EQUAL_INT(1, ap.m5_seen);
    TEST_ASSERT_EQUAL_INT(0, ap.m7_seen);
    TEST_ASSERT_EQUAL_UINT8(0u, rep.pin[0]);
}

static void test_nack_locked_eap_failure(void)
{
    wps_air_cfg_t cfg = make_air_cfg(false);
    wps_air_report_t rep;
    wps_send_result_t sr;
    bool lock;
    uint64_t now;

    /* NACK (config error 18): PIN failed, no secrets returned. */
    fake_ap_t ap;
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    ap.nack_after_m3 = true;
    ap.nack_error = 18u;
    wps_air_t air;
    wps_air_init(&air);
    test_rng_t rng = {0u};
    now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng,
                                            test_tx, &ap));
    pump(&air, &ap, &now, 80);
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_PIN_FAILED, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_NACK, rep.reason);
    TEST_ASSERT_EQUAL_UINT8(0u, rep.pin[0]);
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_FAILED, sr);
    TEST_ASSERT_FALSE(lock);

    /* AP Setup Locked (config error 15): AP_LOCKED + lockout feedback. */
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    ap.nack_after_m3 = true;
    ap.nack_error = WPS_CFG_ERROR_SETUP_LOCKED;
    wps_air_init(&air);
    test_rng_t rng2 = {0u};
    now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng2,
                                            test_tx, &ap));
    pump(&air, &ap, &now, 80);
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_AP_LOCKED, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_CONFIG_ERROR, rep.reason);
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_FAILED, sr);
    TEST_ASSERT_TRUE(lock);

    /* Feedback into the AKN-0027 scanner: AP lockout latches LOCKED. */
    wps_scan_t scan;
    wps_scan_init(&scan);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&scan, NULL, 1000u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_ap_lockout(&scan, 2000u));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_LOCKED, scan.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_AP_LOCKED, scan.stop_reason);

    /* NACK after M5 also maps to PIN_FAILED. */
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    ap.nack_after_m5 = true;
    ap.nack5_error = 18u;
    wps_air_init(&air);
    test_rng_t rng3 = {0u};
    now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng3,
                                            test_tx, &ap));
    pump(&air, &ap, &now, 80);
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_PIN_FAILED, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_NACK, rep.reason);

    /* EAP-Failure: failed attempt with EAP_FAILURE reason. */
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    ap.eap_failure_after_identity = true;
    wps_air_init(&air);
    test_rng_t rng4 = {0u};
    now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng4,
                                            test_tx, &ap));
    pump(&air, &ap, &now, 30);
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_PIN_FAILED, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_EAP_FAILURE, rep.reason);
}

static void test_timeouts_retries_and_tx_failure(void)
{
    wps_air_cfg_t cfg = make_air_cfg(false);
    fake_ap_t ap;
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    wps_air_t air;
    wps_air_init(&air);
    test_rng_t rng = {0u};
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", 0u, test_rng, &rng,
                                            test_tx, &ap));
    /* 3 retries at 600 ms intervals, then timeout. */
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 599999u));
    TEST_ASSERT_EQUAL_UINT32(1u, air.tx_frames);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 600000u));
    TEST_ASSERT_EQUAL_UINT32(2u, air.tx_frames);
    TEST_ASSERT_EQUAL_UINT32(1u, air.retries);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 1200000u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 1800000u));
    TEST_ASSERT_EQUAL_UINT32(4u, air.tx_frames);
    TEST_ASSERT_EQUAL_UINT32(3u, air.retries);
    TEST_ASSERT_FALSE(wps_air_terminal(&air));
    /* Backwards timestamp rejected while active. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_tick(&air, 100u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 2400000u));
    wps_air_report_t rep;
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_TIMEOUT, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_TIMEOUT, rep.reason);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_FAILED, rep.state);
    TEST_ASSERT_EQUAL_UINT8(0u, rep.pin[0]);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_tick(NULL, 100u));

    /* Overall 5 s attempt deadline wins even before retry exhaustion. */
    wps_air_init(&air);
    test_rng_t rng2 = {0u};
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", 0u, test_rng, &rng2,
                                            test_tx, &ap));
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, WPS_AIR_ATTEMPT_TIMEOUT_US));
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_TIMEOUT, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_TIMEOUT, rep.reason);

    /* TX callback failure: retries exhausted -> ERROR/TX. */
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    ap.tx_fail = true;
    wps_air_init(&air);
    test_rng_t rng3 = {0u};
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", 0u, test_rng, &rng3,
                                            test_tx, &ap));
    TEST_ASSERT_EQUAL_UINT32(1u, air.tx_errors);
    TEST_ASSERT_EQUAL_UINT32(0u, air.tx_frames);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 600000u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 1200000u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 1800000u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 2400000u));
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_ERROR, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_TX, rep.reason);
    TEST_ASSERT_EQUAL_UINT32(4u, rep.tx_errors);
}

static void test_stop_and_bad_inputs(void)
{
    wps_air_cfg_t cfg = make_air_cfg(false);
    fake_ap_t ap;
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    wps_air_t air;
    wps_air_init(&air);
    test_rng_t rng = {0u};
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", 10u, test_rng, &rng,
                                            test_tx, &ap));
    memset(air.keys.authkey, 0xAA, sizeof air.keys.authkey);
    memset(air.priv, 0xBB, sizeof air.priv);
    wps_air_stop(&air, 500u);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_STOPPED, air.state);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_STOPPED, air.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_STOPPED, air.reason);
    for (size_t i = 0u; i < sizeof air.keys.authkey; i++) {
        TEST_ASSERT_EQUAL_HEX8(0u, air.keys.authkey[i]);
    }
    for (size_t i = 0u; i < sizeof air.priv; i++) {
        TEST_ASSERT_EQUAL_HEX8(0u, air.priv[i]);
    }
    uint32_t frames_before = air.tx_frames;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 1000000u));
    TEST_ASSERT_EQUAL_UINT32(frames_before, air.tx_frames);
    uint8_t dummy[30];
    memset(dummy, 0, sizeof dummy);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_on_rx(&air, dummy, sizeof dummy, 1000000u));
    wps_air_report_t rep;
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_STOPPED, rep.outcome);
    wps_send_result_t sr;
    bool lock;
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_ERROR, sr);
    wps_air_stop(NULL, 0u);
    wps_air_init(NULL);

    /* Bad start arguments and invalid PIN/version/SSID. */
    wps_air_init(&air);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(NULL, &cfg, "12345670", 0u, test_rng, &rng, test_tx,
                                    &ap));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(&air, NULL, "12345670", 0u, test_rng, &rng, test_tx,
                                    &ap));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(&air, &cfg, NULL, 0u, test_rng, &rng, test_tx, &ap));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(&air, &cfg, "12345671", 0u, test_rng, &rng, test_tx,
                                    &ap));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(&air, &cfg, "1234567", 0u, test_rng, &rng, test_tx,
                                    &ap));
    wps_air_cfg_t bad = cfg;
    bad.version = 0x30u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(&air, &bad, "12345670", 0u, test_rng, &rng, test_tx,
                                    &ap));
    bad = cfg;
    bad.ssid_len = 33u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(&air, &bad, "12345670", 0u, test_rng, &rng, test_tx,
                                    &ap));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(&air, &cfg, "12345670", 0u, NULL, &rng, test_tx, &ap));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_start(&air, &cfg, "12345670", 0u, test_rng, &rng, NULL, &ap));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_on_rx(NULL, dummy, 30u, 0u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_on_rx(&air, NULL, 30u, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_tick(&air, 0u)); /* IDLE no-op */
}

static void test_malformed_frames_rejected(void)
{
    fake_ap_t ap;
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    wps_air_cfg_t cfg = make_air_cfg(false);
    wps_air_t air;
    wps_air_init(&air);
    test_rng_t rng = {0u};
    uint64_t now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng,
                                            test_tx, &ap));

    /* Truncated auth response with matching header is rejected and counted. */
    uint8_t short_auth[29];
    memset(short_auth, 0, sizeof short_auth);
    short_auth[0] = 0xB0u;
    memcpy(&short_auth[4], k_sta, 6u);
    memcpy(&short_auth[10], k_bssid, 6u);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_on_rx(&air, short_auth, sizeof short_auth, now + 10u));
    TEST_ASSERT_EQUAL_UINT32(1u, air.rx_bad);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_AUTH, air.state);
    /* Unrelated frame is ignored without counting as bad. */
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_on_rx(&air, short_auth, 5u, now + 20u));
    TEST_ASSERT_EQUAL_UINT32(1u, air.rx_bad);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_AUTH, air.state);

    /* Auth response with non-zero status fails the attempt (STATUS). */
    ap_send_auth_resp(&air, &ap, 17u, now + 30u);
    wps_air_report_t rep;
    wps_air_report(&air, &rep);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_OUTCOME_ERROR, rep.outcome);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_REASON_STATUS, rep.reason);

    /* Walk to M1_SENT manually, then feed a truncated WSC M2. */
    setup_ap(&ap, (const uint8_t *)"AKN-Lab", 7u, "12345670");
    wps_air_init(&air);
    test_rng_t rng2 = {0u};
    now = 1000u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_start(&air, &cfg, "12345670", now, test_rng, &rng2,
                                            test_tx, &ap));
    uint8_t fr[WPS_AIR_MAX_FRAME];
    size_t fl = 0u;
    TEST_ASSERT_TRUE(pop_frame(&ap, fr, &fl)); /* auth req */
    ap_send_auth_resp(&air, &ap, 0u, now + 10u);
    TEST_ASSERT_TRUE(pop_frame(&ap, fr, &fl)); /* assoc req */
    ap_send_assoc_resp(&air, &ap, 0u, now + 20u);
    TEST_ASSERT_TRUE(pop_frame(&ap, fr, &fl)); /* eapol-start */
    ap_send_identity_req(&air, &ap, now + 30u);
    TEST_ASSERT_TRUE(pop_frame(&ap, fr, &fl)); /* identity resp */
    ap_send_expanded(&air, &ap, WPS_WSC_OPCODE_START, NULL, 0u, now + 40u);
    TEST_ASSERT_TRUE(pop_frame(&ap, fr, &fl)); /* M1 */
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_M1_SENT, air.state);
    uint8_t bad_wsc[9] = {0x10u, 0x4Au, 0x00u, 0x01u, 0x10u,
                          0x10u, 0x22u, 0x00u, 0x01u};
    uint8_t eap[128];
    size_t en = wps_air_build_eap_expanded(WPS_EAP_CODE_REQUEST, 77u, WPS_WSC_OPCODE_MSG,
                                           bad_wsc, sizeof bad_wsc, eap, sizeof eap);
    uint8_t frame[256];
    size_t fn = ap_data_frame(eap, en, frame, sizeof frame);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_on_rx(&air, frame, fn, now + 50u));
    TEST_ASSERT_EQUAL_UINT32(1u, air.rx_bad);
    TEST_ASSERT_EQUAL_INT(WPS_AIR_STATE_M1_SENT, air.state);
}

typedef struct {
    wps_send_result_t result;
    int calls;
} scan_cb_ctx_t;

static wps_send_result_t scan_cb(void *ctx, const char *pin, wps_scan_phase_t phase,
                                 uint32_t index)
{
    scan_cb_ctx_t *c = (scan_cb_ctx_t *)ctx;
    (void)pin;
    (void)phase;
    (void)index;
    c->calls++;
    return c->result;
}

static void test_scan_feedback_and_mapping(void)
{
    wps_air_report_t rep;
    wps_send_result_t sr = WPS_SEND_ERROR;
    bool lock = true;
    memset(&rep, 0, sizeof rep);
    rep.outcome = WPS_AIR_OUTCOME_SUCCESS;
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_FOUND, sr);
    TEST_ASSERT_FALSE(lock);
    rep.outcome = WPS_AIR_OUTCOME_HALF_FOUND;
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_HALF_FOUND, sr);
    rep.outcome = WPS_AIR_OUTCOME_PIN_FAILED;
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_FAILED, sr);
    rep.outcome = WPS_AIR_OUTCOME_AP_LOCKED;
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_FAILED, sr);
    TEST_ASSERT_TRUE(lock);
    rep.outcome = WPS_AIR_OUTCOME_TIMEOUT;
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_FAILED, sr);
    rep.outcome = WPS_AIR_OUTCOME_ERROR;
    wps_air_scan_feedback(&rep, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_ERROR, sr);
    wps_air_scan_feedback(&rep, NULL, NULL);
    wps_air_scan_feedback(NULL, &sr, &lock);
    TEST_ASSERT_EQUAL_INT(WPS_SEND_ERROR, sr);

    /* NACK failures feed the scanner: 3 failures -> BACKOFF. */
    wps_scan_t scan;
    scan_cb_ctx_t sc = {WPS_SEND_FAILED, 0};
    wps_scan_init(&scan);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&scan, NULL, 0u));
    for (uint64_t t = 0u; t < 3u; t++) {
        TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&scan, t * 1000u, scan_cb, &sc));
    }
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_BACKOFF, scan.state);
    TEST_ASSERT_EQUAL_UINT8(1u, scan.lockout_count);
    TEST_ASSERT_EQUAL_UINT64(30000000u, scan.backoff_until_us - 2000u);
    /* In backoff no callback is invoked until the deadline. */
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&scan, 1000000u, scan_cb, &sc));
    TEST_ASSERT_EQUAL_INT(3, sc.calls);

    /* HALF_FOUND switches the scanner to the SECOND phase; FOUND finishes. */
    sc.result = WPS_SEND_HALF_FOUND;
    sc.calls = 0;
    wps_scan_init(&scan);
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_start(&scan, NULL, 0u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&scan, 0u, scan_cb, &sc));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_PHASE_SECOND, scan.phase);
    TEST_ASSERT_EQUAL_UINT32(0u, scan.first_half);
    TEST_ASSERT_EQUAL_UINT32(0u, scan.index);
    sc.result = WPS_SEND_FOUND;
    TEST_ASSERT_EQUAL(AKN_OK, wps_scan_tick(&scan, 1000u, scan_cb, &sc));
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_DONE, scan.state);
    TEST_ASSERT_EQUAL_INT(WPS_SCAN_STOP_FOUND, scan.stop_reason);
    TEST_ASSERT_TRUE(scan.have_found_pin);
    TEST_ASSERT_EQUAL_STRING("00000000", scan.found_pin);

    /* String helpers cover every enum value. */
    TEST_ASSERT_EQUAL_STRING("auth", wps_air_state_str(WPS_AIR_STATE_AUTH));
    TEST_ASSERT_EQUAL_STRING("m7_sent", wps_air_state_str(WPS_AIR_STATE_M7_SENT));
    TEST_ASSERT_EQUAL_STRING("success", wps_air_outcome_str(WPS_AIR_OUTCOME_SUCCESS));
    TEST_ASSERT_EQUAL_STRING("ap_locked", wps_air_outcome_str(WPS_AIR_OUTCOME_AP_LOCKED));
    TEST_ASSERT_EQUAL_STRING("nack", wps_air_reason_str(WPS_AIR_REASON_NACK));
    TEST_ASSERT_EQUAL_STRING("credential", wps_air_reason_str(WPS_AIR_REASON_CREDENTIAL));
    TEST_ASSERT_EQUAL_STRING("?", wps_air_state_str((wps_air_state_t)99));
    TEST_ASSERT_EQUAL_STRING("?", wps_air_outcome_str((wps_air_outcome_t)99));
    TEST_ASSERT_EQUAL_STRING("?", wps_air_reason_str((wps_air_fail_reason_t)99));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_full_exchange_success);
    RUN_TEST(test_split_pin_half_found_and_wrong);
    RUN_TEST(test_second_half_wrong);
    RUN_TEST(test_nack_locked_eap_failure);
    RUN_TEST(test_timeouts_retries_and_tx_failure);
    RUN_TEST(test_stop_and_bad_inputs);
    RUN_TEST(test_malformed_frames_rejected);
    RUN_TEST(test_scan_feedback_and_mapping);
    return UNITY_END();
}
