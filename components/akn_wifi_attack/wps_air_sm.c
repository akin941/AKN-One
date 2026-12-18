/*
 * wps_air_sm.c — bounded WPS on-air attempt state machine (wps_air_core.h,
 * TASKS.md AKN-0028, ADR-0081). Pure: callbacks supply RNG, TX and time.
 * No ESP-IDF headers, no heap, no logging of PINs or key material.
 */
#include "wps_air_core.h"

#include <string.h>

static uint16_t next_seq(uint16_t seq)
{
    uint16_t n = (uint16_t)((seq + WPS_DOT11_SEQ_STEP) & 0x0FF0u);
    return n == 0u ? (uint16_t)WPS_DOT11_SEQ_STEP : n;
}

static bool version_ok(uint8_t version)
{
    return version == WPS_VERSION_1_0 || version == WPS_VERSION_2_0;
}

static void wipe_secrets(wps_air_t *air)
{
    memset(&air->keys, 0, sizeof air->keys);
    memset(air->priv, 0, sizeof air->priv);
    memset(air->last_msg, 0, sizeof air->last_msg);
    memset(air->tx_buf, 0, sizeof air->tx_buf);
    air->last_msg_len = 0u;
    air->tx_len = 0u;
}

void wps_air_init(wps_air_t *air)
{
    if (air == NULL) {
        return;
    }
    memset(air, 0, sizeof(*air));
    air->state = WPS_AIR_STATE_IDLE;
    air->outcome = WPS_AIR_OUTCOME_NONE;
    air->reason = WPS_AIR_REASON_NONE;
}

static void fail_attempt(wps_air_t *air, wps_air_outcome_t outcome,
                         wps_air_fail_reason_t reason, uint64_t now)
{
    air->outcome = outcome;
    air->reason = reason;
    air->state = WPS_AIR_STATE_FAILED;
    air->last_us = now;
    air->transitions++;
    wipe_secrets(air);
}

bool wps_air_terminal(const wps_air_t *air)
{
    if (air == NULL) {
        return true;
    }
    return air->state == WPS_AIR_STATE_DONE || air->state == WPS_AIR_STATE_FAILED ||
           air->state == WPS_AIR_STATE_STOPPED;
}

static bool send_current(wps_air_t *air, uint64_t now)
{
    if (air->tx == NULL || air->tx_len == 0u) {
        air->step_tx_ok = false;
        return false;
    }
    akn_err_t err = air->tx(air->tx_ctx, air->tx_buf, air->tx_len);
    air->step_sent_us = now;
    if (err == AKN_OK) {
        air->tx_frames++;
        air->step_tx_ok = true;
        return true;
    }
    air->tx_errors++;
    air->step_tx_ok = false;
    return false;
}

/* Enter a waiting state with the frame already built in tx_buf. */
static void enter_wait(wps_air_t *air, wps_air_state_t state, uint64_t now)
{
    air->state = state;
    air->step_retries = 0u;
    air->step_tx_ok = false;
    air->step_sent_us = now;
    air->transitions++;
    (void)send_current(air, now);
}

static bool build_eapol_frame(wps_air_t *air, const uint8_t *eapol, size_t eapol_len,
                              uint64_t now)
{
    (void)now;
    air->tx_len = wps_air_build_data_frame(air->cfg.bssid, air->cfg.sta_mac, air->seq, eapol,
                                           eapol_len, air->tx_buf, sizeof air->tx_buf);
    if (air->tx_len == 0u) {
        return false;
    }
    air->seq = next_seq(air->seq);
    return true;
}

static bool build_wsc_frame(wps_air_t *air, const uint8_t *wsc, size_t wsc_len,
                            uint8_t opcode, uint64_t now)
{
    uint8_t eap[WPS_AIR_MAX_FRAME];
    size_t n = wps_air_build_eap_expanded(WPS_EAP_CODE_RESPONSE, air->eap_id, opcode, wsc,
                                          wsc_len, eap, sizeof eap);
    if (n == 0u) {
        return false;
    }
    return build_eapol_frame(air, eap, n, now);
}

static bool enter_assoc(wps_air_t *air, uint64_t now)
{
    air->tx_len = wps_air_build_assoc_req(&air->cfg, air->seq, air->tx_buf,
                                          sizeof air->tx_buf);
    if (air->tx_len == 0u) {
        return false;
    }
    air->seq = next_seq(air->seq);
    enter_wait(air, WPS_AIR_STATE_ASSOC, now);
    return true;
}

static bool enter_eapol_start(wps_air_t *air, uint64_t now)
{
    uint8_t eapol[4];
    size_t n = wps_air_build_eapol_start(eapol, sizeof eapol);
    if (n == 0u || !build_eapol_frame(air, eapol, n, now)) {
        return false;
    }
    enter_wait(air, WPS_AIR_STATE_EAPOL_START, now);
    return true;
}

static bool enter_identity(wps_air_t *air, uint64_t now)
{
    static const uint8_t k_identity[] = {'A', 'K', 'N', '-', 'O', 'n', 'e'};
    uint8_t eapol[64];
    size_t n = wps_air_build_eap_identity(air->eap_id, k_identity, sizeof k_identity, eapol,
                                          sizeof eapol);
    if (n == 0u || !build_eapol_frame(air, eapol, n, now)) {
        return false;
    }
    enter_wait(air, WPS_AIR_STATE_IDENTITY, now);
    return true;
}

static bool enter_m1(wps_air_t *air, uint64_t now)
{
    uint8_t wsc[WPS_AIR_LAST_MSG_MAX];
    size_t n = wps_air_build_m1(&air->cfg, air->nonce_e, air->pub_e, wsc, sizeof wsc);
    if (n == 0u || n > sizeof air->last_msg) {
        return false;
    }
    memcpy(air->last_msg, wsc, n);
    air->last_msg_len = n;
    if (!build_wsc_frame(air, wsc, n, WPS_WSC_OPCODE_MSG, now)) {
        return false;
    }
    enter_wait(air, WPS_AIR_STATE_M1_SENT, now);
    return true;
}

/* Best-effort EAP-Failure frame; never changes the terminal outcome. */
static void send_eap_failure(wps_air_t *air, uint64_t now)
{
    if (air->tx == NULL) {
        return;
    }
    uint8_t eapol[8];
    size_t n = wps_air_build_eap_failure(air->eap_id, eapol, sizeof eapol);
    if (n == 0u) {
        return;
    }
    uint8_t frame[WPS_AIR_MAX_FRAME];
    size_t fn = wps_air_build_data_frame(air->cfg.bssid, air->cfg.sta_mac, air->seq, eapol,
                                         n, frame, sizeof frame);
    if (fn == 0u) {
        return;
    }
    air->seq = next_seq(air->seq);
    if (air->tx(air->tx_ctx, frame, fn) == AKN_OK) {
        air->tx_frames++;
    } else {
        air->tx_errors++;
    }
    (void)now;
}

static bool verify_authenticator(const wps_air_t *air, const wps_air_wsc_t *wsc,
                                 const uint8_t *payload)
{
    uint8_t calc[WPS_AUTHENTICATOR_LEN];
    wps_authenticator(air->keys.authkey, air->last_msg, air->last_msg_len, payload,
                      wsc->auth_prefix_len, calc);
    return wps_ct_equal(calc, wsc->authenticator, WPS_AUTHENTICATOR_LEN);
}

static bool settings_get_nonce(const uint8_t *plain, size_t len, uint16_t attr,
                               uint8_t out[WPS_NONCE_LEN])
{
    wps_attr_list_t list;
    if (wps_tlv_parse(plain, len, &list) != AKN_OK || list.duplicate) {
        return false;
    }
    return wps_get_nonce(plain, &list, attr, out) == AKN_OK;
}

static bool store_last_msg(wps_air_t *air, const uint8_t *payload, size_t len)
{
    if (len == 0u || len > sizeof air->last_msg) {
        return false;
    }
    memcpy(air->last_msg, payload, len);
    air->last_msg_len = len;
    return true;
}

static bool rng_bytes(wps_air_t *air, uint8_t *out, size_t len)
{
    return air->rng != NULL && air->rng(air->rng_ctx, out, len);
}

static void make_msg_ctx(const wps_air_t *air, wps_air_msg_ctx_t *ctx)
{
    memset(ctx, 0, sizeof(*ctx));
    ctx->cfg = &air->cfg;
    ctx->keys = &air->keys;
    memcpy(ctx->nonce_e, air->nonce_e, WPS_NONCE_LEN);
    memcpy(ctx->nonce_r, air->nonce_r, WPS_NONCE_LEN);
    ctx->pub_e = air->pub_e;
    ctx->pub_r = air->pub_r;
    memcpy(ctx->e_snonce1, air->e_snonce1, WPS_SECRET_NONCE_LEN);
    memcpy(ctx->e_snonce2, air->e_snonce2, WPS_SECRET_NONCE_LEN);
    ctx->prev = air->last_msg;
    ctx->prev_len = air->last_msg_len;
}

static bool send_wsc_reply(wps_air_t *air, const uint8_t *wsc, size_t len, uint8_t opcode,
                           wps_air_state_t state, uint64_t now)
{
    if (len == 0u || len > sizeof air->last_msg || !build_wsc_frame(air, wsc, len, opcode, now)) {
        return false;
    }
    enter_wait(air, state, now);
    return true;
}

static bool nonce_e_matches(const wps_air_t *air, const wps_air_wsc_t *w)
{
    return w->has_nonce_e && memcmp(w->nonce_e, air->nonce_e, WPS_NONCE_LEN) == 0;
}

static akn_err_t handle_m2(wps_air_t *air, const uint8_t *payload, size_t len, uint64_t now)
{
    wps_air_wsc_t w;
    if (wps_air_parse_m2(payload, len, &w) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!nonce_e_matches(air, &w)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!wps_dh_public_key_valid(w.pub_r)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    memcpy(air->nonce_r, w.nonce_r, WPS_NONCE_LEN);
    memcpy(air->pub_r, w.pub_r, WPS_DH_PUBKEY_LEN);
    uint8_t shared[WPS_DH_SHARED_LEN];
    if (wps_dh_compute_shared(air->priv, air->pub_r, shared) != AKN_OK ||
        !akn_wps_derive_keys(shared, air->nonce_e, air->cfg.sta_mac, air->nonce_r, &air->keys)) {
        memset(shared, 0, sizeof shared);
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    memset(shared, 0, sizeof shared);
    if (!verify_authenticator(air, &w, payload)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_AUTHENTICATOR, now);
        return AKN_OK;
    }
    if (!store_last_msg(air, payload, len)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now);
        return AKN_OK;
    }
    if (!rng_bytes(air, air->e_snonce1, WPS_SECRET_NONCE_LEN) ||
        !rng_bytes(air, air->e_snonce2, WPS_SECRET_NONCE_LEN)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_RNG, now);
        return AKN_OK;
    }
    wps_air_msg_ctx_t ctx;
    make_msg_ctx(air, &ctx);
    uint8_t m3[WPS_AIR_LAST_MSG_MAX];
    size_t n = wps_air_build_m3(&ctx, (const uint8_t *)air->pin, WPS_PIN_LEN, m3, sizeof m3);
    if (n == 0u || !send_wsc_reply(air, m3, n, WPS_WSC_OPCODE_MSG, WPS_AIR_STATE_M3_SENT,
                                   now)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    if (!store_last_msg(air, m3, n)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now);
    }
    return AKN_OK;
}

static akn_err_t handle_m4(wps_air_t *air, const uint8_t *payload, size_t len, uint64_t now)
{
    wps_air_wsc_t w;
    if (wps_air_parse_m4(payload, len, &w) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!nonce_e_matches(air, &w)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!verify_authenticator(air, &w, payload)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_AUTHENTICATOR, now);
        return AKN_OK;
    }
    uint8_t plain[WPS_AIR_MAX_ENC];
    size_t plain_len = 0u;
    if (wps_air_decrypt_settings(&air->keys, w.enc, w.enc_len, plain, sizeof plain,
                                 &plain_len) != AKN_OK ||
        !settings_get_nonce(plain, plain_len, WPS_ATTR_R_SNONCE1, air->r_snonce1)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    memcpy(air->r_hash1, w.r_hash1, WPS_SHA256_LEN);
    memcpy(air->r_hash2, w.r_hash2, WPS_SHA256_LEN);
    air->have_r_hash = true;
    uint8_t psk1[WPS_PSK_LEN];
    uint8_t psk2[WPS_PSK_LEN];
    uint8_t hash[WPS_SHA256_LEN];
    if (!akn_wps_derive_psk(air->keys.authkey, (const uint8_t *)air->pin, WPS_PIN_LEN, psk1,
                        psk2) ||
        !wps_hash(air->keys.authkey, air->r_snonce1, psk1, air->pub_e, WPS_DH_PUBKEY_LEN,
                  air->pub_r, WPS_DH_PUBKEY_LEN, hash)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    if (!wps_ct_equal(hash, air->r_hash1, WPS_SHA256_LEN)) {
        send_eap_failure(air, now);
        fail_attempt(air, WPS_AIR_OUTCOME_PIN_FAILED, WPS_AIR_REASON_R_HASH_MISMATCH, now);
        return AKN_OK;
    }
    if (air->cfg.first_half_only) {
        send_eap_failure(air, now);
        air->outcome = WPS_AIR_OUTCOME_HALF_FOUND;
        air->reason = WPS_AIR_REASON_NONE;
        air->state = WPS_AIR_STATE_DONE;
        air->last_us = now;
        air->transitions++;
        wipe_secrets(air);
        return AKN_OK;
    }
    if (!store_last_msg(air, payload, len)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now);
        return AKN_OK;
    }
    wps_air_msg_ctx_t ctx;
    make_msg_ctx(air, &ctx);
    uint8_t m5[WPS_AIR_LAST_MSG_MAX];
    size_t n = wps_air_build_m5(&ctx, air->e_snonce1, m5, sizeof m5);
    if (n == 0u || !send_wsc_reply(air, m5, n, WPS_WSC_OPCODE_MSG, WPS_AIR_STATE_M5_SENT,
                                   now)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    if (!store_last_msg(air, m5, n)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now);
    }
    return AKN_OK;
}

static akn_err_t handle_m6(wps_air_t *air, const uint8_t *payload, size_t len, uint64_t now)
{
    wps_air_wsc_t w;
    if (wps_air_parse_m6(payload, len, &w) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!nonce_e_matches(air, &w)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!verify_authenticator(air, &w, payload)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_AUTHENTICATOR, now);
        return AKN_OK;
    }
    uint8_t plain[WPS_AIR_MAX_ENC];
    size_t plain_len = 0u;
    if (wps_air_decrypt_settings(&air->keys, w.enc, w.enc_len, plain, sizeof plain,
                                 &plain_len) != AKN_OK ||
        !settings_get_nonce(plain, plain_len, WPS_ATTR_R_SNONCE2, air->r_snonce2) ||
        !air->have_r_hash) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    uint8_t psk1[WPS_PSK_LEN];
    uint8_t psk2[WPS_PSK_LEN];
    uint8_t hash[WPS_SHA256_LEN];
    if (!akn_wps_derive_psk(air->keys.authkey, (const uint8_t *)air->pin, WPS_PIN_LEN, psk1,
                        psk2) ||
        !wps_hash(air->keys.authkey, air->r_snonce2, psk2, air->pub_e, WPS_DH_PUBKEY_LEN,
                  air->pub_r, WPS_DH_PUBKEY_LEN, hash)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    if (!wps_ct_equal(hash, air->r_hash2, WPS_SHA256_LEN)) {
        send_eap_failure(air, now);
        fail_attempt(air, WPS_AIR_OUTCOME_PIN_FAILED, WPS_AIR_REASON_R_HASH_MISMATCH, now);
        return AKN_OK;
    }
    if (!store_last_msg(air, payload, len)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now);
        return AKN_OK;
    }
    wps_air_msg_ctx_t ctx;
    make_msg_ctx(air, &ctx);
    uint8_t m7[WPS_AIR_LAST_MSG_MAX];
    size_t n = wps_air_build_m7(&ctx, air->e_snonce2, m7, sizeof m7);
    if (n == 0u || !send_wsc_reply(air, m7, n, WPS_WSC_OPCODE_MSG, WPS_AIR_STATE_M7_SENT,
                                   now)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    if (!store_last_msg(air, m7, n)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now);
    }
    return AKN_OK;
}

static akn_err_t handle_m8(wps_air_t *air, const uint8_t *payload, size_t len, uint64_t now)
{
    wps_air_wsc_t w;
    if (wps_air_parse_m8(payload, len, &w) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!nonce_e_matches(air, &w)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!verify_authenticator(air, &w, payload)) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_AUTHENTICATOR, now);
        return AKN_OK;
    }
    uint8_t plain[WPS_AIR_MAX_ENC];
    size_t plain_len = 0u;
    if (wps_air_decrypt_settings(&air->keys, w.enc, w.enc_len, plain, sizeof plain,
                                 &plain_len) != AKN_OK) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CRYPTO, now);
        return AKN_OK;
    }
    if (wps_air_extract_credential(plain, plain_len, &air->cred) != AKN_OK) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_CREDENTIAL, now);
        return AKN_OK;
    }
    air->have_cred = true;
    uint8_t done[64];
    size_t dn = wps_air_build_wsc_done(air->nonce_e, air->nonce_r, done, sizeof done);
    if (dn > 0u && build_wsc_frame(air, done, dn, WPS_WSC_OPCODE_DONE, now)) {
        if (air->tx != NULL && air->tx(air->tx_ctx, air->tx_buf, air->tx_len) == AKN_OK) {
            air->tx_frames++;
        } else {
            air->tx_errors++;
        }
    }
    air->outcome = WPS_AIR_OUTCOME_SUCCESS;
    air->reason = WPS_AIR_REASON_NONE;
    air->state = WPS_AIR_STATE_DONE;
    air->last_us = now;
    air->transitions++;
    wipe_secrets(air);
    return AKN_OK;
}

static akn_err_t handle_nack(wps_air_t *air, const uint8_t *payload, size_t len, uint64_t now)
{
    wps_air_wsc_t w;
    if (wps_air_parse_nack(payload, len, &w) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!nonce_e_matches(air, &w)) {
        return AKN_ERR_INVALID_ARG;
    }
    send_eap_failure(air, now);
    if (w.config_error == WPS_CFG_ERROR_SETUP_LOCKED) {
        fail_attempt(air, WPS_AIR_OUTCOME_AP_LOCKED, WPS_AIR_REASON_CONFIG_ERROR, now);
    } else {
        fail_attempt(air, WPS_AIR_OUTCOME_PIN_FAILED, WPS_AIR_REASON_NACK, now);
    }
    return AKN_OK;
}

static bool mgmt_like(const uint8_t *frame, size_t len, uint8_t subtype_byte,
                      const uint8_t bssid[WPS_MAC_LEN], const uint8_t sta[WPS_MAC_LEN])
{
    return len >= WPS_DOT11_HDR_LEN && frame[0] == subtype_byte &&
           memcmp(&frame[4], sta, WPS_MAC_LEN) == 0 &&
           memcmp(&frame[10], bssid, WPS_MAC_LEN) == 0;
}

static bool data_like(const uint8_t *frame, size_t len, const uint8_t bssid[WPS_MAC_LEN],
                      const uint8_t sta[WPS_MAC_LEN])
{
    return len >= WPS_DOT11_HDR_LEN && frame[0] == 0x08u && (frame[1] & 0x03u) == 0x02u &&
           memcmp(&frame[4], sta, WPS_MAC_LEN) == 0 &&
           memcmp(&frame[10], bssid, WPS_MAC_LEN) == 0;
}

static akn_err_t handle_eap(wps_air_t *air, const uint8_t *frame, size_t len, uint64_t now)
{
    wps_air_eap_t eap;
    if (wps_air_parse_eap_frame(frame, len, air->cfg.bssid, air->cfg.sta_mac, &eap) !=
        AKN_OK) {
        if (data_like(frame, len, air->cfg.bssid, air->cfg.sta_mac)) {
            air->rx_bad++;
            return AKN_ERR_INVALID_ARG;
        }
        return AKN_OK; /* unrelated frame */
    }
    air->rx_frames++;
    if (eap.eap_code == WPS_EAP_CODE_FAILURE) {
        fail_attempt(air, WPS_AIR_OUTCOME_PIN_FAILED, WPS_AIR_REASON_EAP_FAILURE, now);
        return AKN_OK;
    }
    if (eap.eap_code != WPS_EAP_CODE_REQUEST) {
        return AKN_OK; /* Success or non-request frames are not progress */
    }
    air->eap_id = eap.eap_id;
    if (eap.eap_type == WPS_EAP_TYPE_IDENTITY) {
        if (air->state == WPS_AIR_STATE_EAPOL_START ||
            air->state == WPS_AIR_STATE_IDENTITY) {
            if (!enter_identity(air, now)) {
                fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now);
            }
        }
        return AKN_OK;
    }
    if (!eap.is_wsc_expanded) {
        return AKN_OK;
    }
    uint8_t op = eap.wsc_opcode;
    if (air->state == WPS_AIR_STATE_EAPOL_START || air->state == WPS_AIR_STATE_IDENTITY) {
        if (op == WPS_WSC_OPCODE_START) {
            if (!enter_m1(air, now)) {
                fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now);
            }
        }
        return AKN_OK;
    }
    if (op == WPS_WSC_OPCODE_NACK) {
        akn_err_t err = handle_nack(air, eap.wsc, eap.wsc_len, now);
        if (err != AKN_OK) {
            air->rx_bad++;
        }
        return err;
    }
    if (op != WPS_WSC_OPCODE_MSG) {
        return AKN_OK; /* ACK/Done or unknown opcode ignored */
    }
    wps_attr_list_t list;
    if (wps_tlv_parse(eap.wsc, eap.wsc_len, &list) != AKN_OK || list.duplicate) {
        air->rx_bad++;
        return AKN_ERR_INVALID_ARG;
    }
    uint8_t msg_type = 0u;
    if (wps_get_u8(eap.wsc, &list, WPS_ATTR_MSG_TYPE, &msg_type) != AKN_OK) {
        air->rx_bad++;
        return AKN_ERR_INVALID_ARG;
    }
    if (msg_type == WPS_MSGTYPE_NACK) {
        akn_err_t err = handle_nack(air, eap.wsc, eap.wsc_len, now);
        if (err != AKN_OK) {
            air->rx_bad++;
        }
        return err;
    }
    if (air->state == WPS_AIR_STATE_M1_SENT) {
        if (msg_type == WPS_MSGTYPE_M2D) {
            wps_air_wsc_t w;
            if (wps_air_parse_wsc_msg(eap.wsc, eap.wsc_len, &w) == AKN_OK && w.has_nonce_r) {
                memcpy(air->nonce_r, w.nonce_r, WPS_NONCE_LEN);
                uint8_t ack[64];
                size_t an = wps_air_build_wsc_ack(air->nonce_e, air->nonce_r, ack, sizeof ack);
                if (an > 0u && build_wsc_frame(air, ack, an, WPS_WSC_OPCODE_ACK, now)) {
                    (void)send_current(air, now);
                }
            }
            return AKN_OK;
        }
        if (msg_type != WPS_MSGTYPE_M2) {
            return AKN_OK;
        }
        akn_err_t err = handle_m2(air, eap.wsc, eap.wsc_len, now);
        if (err != AKN_OK) {
            air->rx_bad++;
        }
        return err;
    }
    if (air->state == WPS_AIR_STATE_M3_SENT) {
        if (msg_type != WPS_MSGTYPE_M4) {
            return AKN_OK;
        }
        akn_err_t err = handle_m4(air, eap.wsc, eap.wsc_len, now);
        if (err != AKN_OK) {
            air->rx_bad++;
        }
        return err;
    }
    if (air->state == WPS_AIR_STATE_M5_SENT) {
        if (msg_type != WPS_MSGTYPE_M6) {
            return AKN_OK;
        }
        akn_err_t err = handle_m6(air, eap.wsc, eap.wsc_len, now);
        if (err != AKN_OK) {
            air->rx_bad++;
        }
        return err;
    }
    if (air->state == WPS_AIR_STATE_M7_SENT) {
        if (msg_type != WPS_MSGTYPE_M8) {
            return AKN_OK;
        }
        akn_err_t err = handle_m8(air, eap.wsc, eap.wsc_len, now);
        if (err != AKN_OK) {
            air->rx_bad++;
        }
        return err;
    }
    return AKN_OK;
}

akn_err_t wps_air_on_rx(wps_air_t *air, const uint8_t *frame, size_t len, uint64_t now_us)
{
    if (air == NULL || frame == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (air->state == WPS_AIR_STATE_IDLE || wps_air_terminal(air)) {
        return AKN_OK;
    }
    if (now_us < air->last_us) {
        return AKN_ERR_INVALID_ARG;
    }
    air->last_us = now_us;
    if (air->state == WPS_AIR_STATE_AUTH) {
        if (!mgmt_like(frame, len, 0xB0u, air->cfg.bssid, air->cfg.sta_mac)) {
            return AKN_OK;
        }
        uint16_t status = 0xFFFFu;
        if (wps_air_parse_auth_resp(frame, len, air->cfg.bssid, air->cfg.sta_mac,
                                    &status) != AKN_OK) {
            air->rx_bad++;
            return AKN_ERR_INVALID_ARG;
        }
        air->rx_frames++;
        if (status != 0u) {
            fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_STATUS, now_us);
            return AKN_OK;
        }
        if (!enter_assoc(air, now_us)) {
            fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now_us);
        }
        return AKN_OK;
    }
    if (air->state == WPS_AIR_STATE_ASSOC) {
        if (!mgmt_like(frame, len, 0x10u, air->cfg.bssid, air->cfg.sta_mac)) {
            return AKN_OK;
        }
        uint16_t status = 0xFFFFu;
        if (wps_air_parse_assoc_resp(frame, len, air->cfg.bssid, air->cfg.sta_mac,
                                     &status) != AKN_OK) {
            air->rx_bad++;
            return AKN_ERR_INVALID_ARG;
        }
        air->rx_frames++;
        if (status != 0u) {
            fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_STATUS, now_us);
            return AKN_OK;
        }
        if (!enter_eapol_start(air, now_us)) {
            fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now_us);
        }
        return AKN_OK;
    }
    return handle_eap(air, frame, len, now_us);
}

akn_err_t wps_air_start(wps_air_t *air, const wps_air_cfg_t *cfg, const char *pin,
                        uint64_t now_us, wps_rng_fn rng, void *rng_ctx, wps_air_tx_fn tx,
                        void *tx_ctx)
{
    if (air == NULL || cfg == NULL || pin == NULL || rng == NULL || tx == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (air->state != WPS_AIR_STATE_IDLE && !wps_air_terminal(air)) {
        return AKN_ERR_STATE;
    }
    wps_air_cfg_t c = *cfg;
    if (c.ssid_len > sizeof c.ssid) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c.version == 0u) {
        c.version = WPS_VERSION_1_0;
    }
    if (!version_ok(c.version)) {
        return AKN_ERR_INVALID_ARG;
    }
    bool trivial = false;
    if (wps_pin_validate(pin, WPS_PIN_LEN, &trivial) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    (void)trivial;
    memset(air, 0, sizeof(*air));
    air->cfg = c;
    memcpy(air->pin, pin, WPS_PIN_LEN);
    air->pin[WPS_PIN_LEN] = '\0';
    air->rng = rng;
    air->rng_ctx = rng_ctx;
    air->tx = tx;
    air->tx_ctx = tx_ctx;
    air->seq = c.seq_init;
    air->state = WPS_AIR_STATE_IDLE;
    air->outcome = WPS_AIR_OUTCOME_NONE;
    air->reason = WPS_AIR_REASON_NONE;
    air->started_us = now_us;
    air->last_us = now_us;
    air->step_sent_us = now_us;
    if (!rng_bytes(air, air->nonce_e, WPS_NONCE_LEN) ||
        wps_dh_generate_keypair(rng, rng_ctx, air->priv, air->pub_e) != AKN_OK) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_RNG, now_us);
        return AKN_ERR_IO;
    }
    air->tx_len = wps_air_build_auth_req(&air->cfg, air->seq, air->tx_buf,
                                         sizeof air->tx_buf);
    if (air->tx_len == 0u) {
        fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_MALFORMED, now_us);
        return AKN_ERR_IO;
    }
    air->seq = next_seq(air->seq);
    enter_wait(air, WPS_AIR_STATE_AUTH, now_us);
    return AKN_OK;
}

akn_err_t wps_air_tick(wps_air_t *air, uint64_t now_us)
{
    if (air == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (air->state == WPS_AIR_STATE_IDLE || wps_air_terminal(air)) {
        return AKN_OK;
    }
    if (now_us < air->last_us) {
        return AKN_ERR_INVALID_ARG;
    }
    air->last_us = now_us;
    if (now_us - air->started_us >= WPS_AIR_ATTEMPT_TIMEOUT_US) {
        fail_attempt(air, WPS_AIR_OUTCOME_TIMEOUT, WPS_AIR_REASON_TIMEOUT, now_us);
        return AKN_OK;
    }
    if (now_us - air->step_sent_us >= WPS_AIR_RETRY_INTERVAL_US) {
        if (air->step_retries < WPS_AIR_MAX_RETRIES) {
            air->step_retries++;
            air->retries++;
            (void)send_current(air, now_us);
        } else if (!air->step_tx_ok) {
            fail_attempt(air, WPS_AIR_OUTCOME_ERROR, WPS_AIR_REASON_TX, now_us);
        } else {
            fail_attempt(air, WPS_AIR_OUTCOME_TIMEOUT, WPS_AIR_REASON_TIMEOUT, now_us);
        }
    }
    return AKN_OK;
}

void wps_air_stop(wps_air_t *air, uint64_t now_us)
{
    if (air == NULL) {
        return;
    }
    if (now_us > air->last_us) {
        air->last_us = now_us;
    }
    air->outcome = WPS_AIR_OUTCOME_STOPPED;
    air->reason = WPS_AIR_REASON_STOPPED;
    air->state = WPS_AIR_STATE_STOPPED;
    air->transitions++;
    wipe_secrets(air);
}

void wps_air_report(const wps_air_t *air, wps_air_report_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof(*out));
    if (air == NULL) {
        return;
    }
    out->state = air->state;
    out->outcome = air->outcome;
    out->reason = air->reason;
    out->tx_frames = air->tx_frames;
    out->tx_errors = air->tx_errors;
    out->retries = air->retries;
    out->rx_frames = air->rx_frames;
    out->rx_bad = air->rx_bad;
    out->transitions = air->transitions;
    out->elapsed_us = (air->last_us >= air->started_us)
                          ? (air->last_us - air->started_us)
                          : 0u;
    if (air->outcome == WPS_AIR_OUTCOME_SUCCESS && air->have_cred) {
        memcpy(out->pin, air->pin, WPS_PIN_LEN);
        out->pin[WPS_PIN_LEN] = '\0';
        out->ssid_len = air->cred.ssid_len;
        memcpy(out->ssid, air->cred.ssid, air->cred.ssid_len);
        out->ssid[air->cred.ssid_len] = '\0';
        out->psk_len = air->cred.network_key_len;
        memcpy(out->psk, air->cred.network_key, air->cred.network_key_len);
        out->psk[air->cred.network_key_len] = '\0';
        out->auth_type = air->cred.has_auth_type ? air->cred.auth_type : 0u;
        out->encr_type = air->cred.has_encr_type ? air->cred.encr_type : 0u;
    }
}

void wps_air_scan_feedback(const wps_air_report_t *report, wps_send_result_t *send_result,
                           bool *ap_lockout)
{
    if (ap_lockout != NULL) {
        *ap_lockout = false;
    }
    if (send_result == NULL) {
        return;
    }
    if (report == NULL) {
        *send_result = WPS_SEND_ERROR;
        return;
    }
    switch (report->outcome) {
        case WPS_AIR_OUTCOME_SUCCESS:
            *send_result = WPS_SEND_FOUND;
            break;
        case WPS_AIR_OUTCOME_HALF_FOUND:
            *send_result = WPS_SEND_HALF_FOUND;
            break;
        case WPS_AIR_OUTCOME_PIN_FAILED:
            *send_result = WPS_SEND_FAILED;
            break;
        case WPS_AIR_OUTCOME_AP_LOCKED:
            *send_result = WPS_SEND_FAILED;
            if (ap_lockout != NULL) {
                *ap_lockout = true;
            }
            break;
        case WPS_AIR_OUTCOME_TIMEOUT:
            *send_result = WPS_SEND_FAILED;
            break;
        case WPS_AIR_OUTCOME_ERROR:
        case WPS_AIR_OUTCOME_STOPPED:
        case WPS_AIR_OUTCOME_NONE:
            *send_result = WPS_SEND_ERROR;
            break;
    }
}

const char *wps_air_state_str(wps_air_state_t state)
{
    switch (state) {
        case WPS_AIR_STATE_IDLE:
            return "idle";
        case WPS_AIR_STATE_AUTH:
            return "auth";
        case WPS_AIR_STATE_ASSOC:
            return "assoc";
        case WPS_AIR_STATE_EAPOL_START:
            return "eapol_start";
        case WPS_AIR_STATE_IDENTITY:
            return "identity";
        case WPS_AIR_STATE_M1_SENT:
            return "m1_sent";
        case WPS_AIR_STATE_M3_SENT:
            return "m3_sent";
        case WPS_AIR_STATE_M5_SENT:
            return "m5_sent";
        case WPS_AIR_STATE_M7_SENT:
            return "m7_sent";
        case WPS_AIR_STATE_DONE:
            return "done";
        case WPS_AIR_STATE_FAILED:
            return "failed";
        case WPS_AIR_STATE_STOPPED:
            return "stopped";
    }
    return "?";
}

const char *wps_air_outcome_str(wps_air_outcome_t outcome)
{
    switch (outcome) {
        case WPS_AIR_OUTCOME_NONE:
            return "none";
        case WPS_AIR_OUTCOME_SUCCESS:
            return "success";
        case WPS_AIR_OUTCOME_HALF_FOUND:
            return "half_found";
        case WPS_AIR_OUTCOME_PIN_FAILED:
            return "pin_failed";
        case WPS_AIR_OUTCOME_AP_LOCKED:
            return "ap_locked";
        case WPS_AIR_OUTCOME_TIMEOUT:
            return "timeout";
        case WPS_AIR_OUTCOME_ERROR:
            return "error";
        case WPS_AIR_OUTCOME_STOPPED:
            return "stopped";
    }
    return "?";
}

const char *wps_air_reason_str(wps_air_fail_reason_t reason)
{
    switch (reason) {
        case WPS_AIR_REASON_NONE:
            return "none";
        case WPS_AIR_REASON_NACK:
            return "nack";
        case WPS_AIR_REASON_EAP_FAILURE:
            return "eap_failure";
        case WPS_AIR_REASON_R_HASH_MISMATCH:
            return "r_hash_mismatch";
        case WPS_AIR_REASON_CONFIG_ERROR:
            return "config_error";
        case WPS_AIR_REASON_TIMEOUT:
            return "timeout";
        case WPS_AIR_REASON_TX:
            return "tx";
        case WPS_AIR_REASON_RNG:
            return "rng";
        case WPS_AIR_REASON_CRYPTO:
            return "crypto";
        case WPS_AIR_REASON_AUTHENTICATOR:
            return "authenticator";
        case WPS_AIR_REASON_MALFORMED:
            return "malformed";
        case WPS_AIR_REASON_STATUS:
            return "status";
        case WPS_AIR_REASON_CREDENTIAL:
            return "credential";
        case WPS_AIR_REASON_STOPPED:
            return "stopped";
    }
    return "?";
}
