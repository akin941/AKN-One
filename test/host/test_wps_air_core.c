/*
 * test_wps_air_core.c — pure WPS on-air frame codec (wps_air_core.h,
 * TASKS.md AKN-0028, ADR-0081): 802.11 auth/assoc/data frames, EAPOL/EAP
 * encapsulation, WSC M1/M3/M5/M7 builders, M2/M4/M6/M8/ACK/NACK/Done
 * parsers, Encrypted Settings KWA verification, Credential encoding.
 * Host-only.
 */
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

#include "unity.h"
#include "wps_air_core.h"
#include "wps_crypto.h"
#include "wps_dh.h"

void setUp(void) {}
void tearDown(void) {}

static const uint8_t k_bssid[6] = {0x02u, 0x11u, 0x22u, 0x33u, 0x44u, 0x55u};
static const uint8_t k_sta[6] = {0x02u, 0xAAu, 0xBBu, 0xCCu, 0xDDu, 0xEEu};

static wps_air_cfg_t make_cfg(void)
{
    wps_air_cfg_t cfg;
    wps_air_cfg_default(&cfg, k_bssid, k_sta, (const uint8_t *)"AKN-Lab", 7u);
    memset(cfg.uuid_e, 0x5Au, sizeof cfg.uuid_e);
    return cfg;
}

static void test_cfg_and_80211_builders(void)
{
    wps_air_cfg_t cfg = make_cfg();
    TEST_ASSERT_EQUAL_UINT8(7u, cfg.ssid_len);
    TEST_ASSERT_EQUAL_HEX8(WPS_VERSION_1_0, cfg.version);
    TEST_ASSERT_EQUAL_HEX16(0x0020u, cfg.auth_type);
    TEST_ASSERT_EQUAL_HEX16(0x0008u, cfg.encr_type);

    wps_air_cfg_t empty;
    memset(&empty, 0xEE, sizeof empty);
    wps_air_cfg_default(&empty, NULL, NULL, NULL, 0u);
    TEST_ASSERT_EQUAL_UINT8(0u, empty.ssid_len);
    wps_air_cfg_default(NULL, k_bssid, k_sta, NULL, 0u);

    uint8_t frame[256];
    /* Auth request: FC 0xB0 0x00, addr1=BSSID, addr2=STA, addr3=BSSID,
     * algo 0, seq 1, status 0. */
    size_t n = wps_air_build_auth_req(&cfg, 0x0010u, frame, sizeof frame);
    TEST_ASSERT_EQUAL_UINT(30u, n);
    TEST_ASSERT_EQUAL_HEX8(0xB0u, frame[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[1]);
    TEST_ASSERT_EQUAL_MEMORY(k_bssid, &frame[4], 6u);
    TEST_ASSERT_EQUAL_MEMORY(k_sta, &frame[10], 6u);
    TEST_ASSERT_EQUAL_MEMORY(k_bssid, &frame[16], 6u);
    TEST_ASSERT_EQUAL_HEX8(0x10u, frame[22]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[24]);
    TEST_ASSERT_EQUAL_HEX8(0x01u, frame[26]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[28]);
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_auth_req(NULL, 0u, frame, sizeof frame));
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_auth_req(&cfg, 0u, frame, 20u));

    /* Assoc request: body capability/listen, SSID IE, supported rates
     * (1/2/5.5/11 + 6/9/12/18), extended rates (24/36/48/54), WSC IE. */
    n = wps_air_build_assoc_req(&cfg, 0x0020u, frame, sizeof frame);
    TEST_ASSERT_GREATER_THAN_UINT(24u, n);
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[1]);
    TEST_ASSERT_EQUAL_MEMORY(k_bssid, &frame[4], 6u);
    TEST_ASSERT_EQUAL_HEX8(0x31u, frame[24]);
    TEST_ASSERT_EQUAL_HEX8(0x04u, frame[25]);
    /* SSID IE at 28. */
    TEST_ASSERT_EQUAL_HEX8(0x00u, frame[28]);
    TEST_ASSERT_EQUAL_HEX8(7u, frame[29]);
    TEST_ASSERT_EQUAL_MEMORY("AKN-Lab", &frame[30], 7u);
    /* Supported rates IE (8 rates) then extended rates (4 rates). */
    size_t off = 37u;
    TEST_ASSERT_EQUAL_HEX8(0x01u, frame[off]);
    TEST_ASSERT_EQUAL_HEX8(8u, frame[off + 1u]);
    static const uint8_t rates[8] = {0x82u, 0x84u, 0x8Bu, 0x96u,
                                     0x0Cu, 0x12u, 0x18u, 0x24u};
    TEST_ASSERT_EQUAL_MEMORY(rates, &frame[off + 2u], 8u);
    off += 10u;
    TEST_ASSERT_EQUAL_HEX8(0x32u, frame[off]);
    TEST_ASSERT_EQUAL_HEX8(4u, frame[off + 1u]);
    static const uint8_t ext[4] = {0x30u, 0x48u, 0x60u, 0x6Cu};
    TEST_ASSERT_EQUAL_MEMORY(ext, &frame[off + 2u], 4u);
    off += 6u;
    static const uint8_t wsc_ie[16] = {0xDDu, 0x0Eu, 0x00u, 0x50u, 0xF2u, 0x04u,
                                       0x10u, 0x4Au, 0x00u, 0x01u, 0x10u, 0x10u,
                                       0x3Au, 0x00u, 0x01u, 0x02u};
    TEST_ASSERT_EQUAL_MEMORY(wsc_ie, &frame[off], 16u);
    TEST_ASSERT_EQUAL_UINT(off + 16u, n);
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_assoc_req(NULL, 0u, frame, sizeof frame));
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_assoc_req(&cfg, 0u, NULL, sizeof frame));

    /* Auth response parse (AP -> STA): success, reject, wrong address, short. */
    uint8_t resp[30];
    memset(resp, 0, sizeof resp);
    uint16_t fc = 0x00B0u;
    resp[0] = (uint8_t)(fc & 0xFFu);
    resp[1] = (uint8_t)(fc >> 8);
    memcpy(&resp[4], k_sta, 6u);
    memcpy(&resp[10], k_bssid, 6u);
    memcpy(&resp[16], k_bssid, 6u);
    resp[26] = 0x02u; /* sequence 2 */
    uint16_t status = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_auth_resp(resp, 30u, k_bssid, k_sta, &status));
    TEST_ASSERT_EQUAL_UINT16(0u, status);
    resp[28] = 0x11u; /* status 17 */
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_auth_resp(resp, 30u, k_bssid, k_sta, &status));
    TEST_ASSERT_EQUAL_UINT16(17u, status);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_parse_auth_resp(resp, 29u, k_bssid, k_sta, &status));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_parse_auth_resp(resp, 30u, k_sta, k_bssid, &status));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_parse_auth_resp(resp, 30u, k_bssid, k_sta, NULL));

    /* Assoc response parse: status at body+2. */
    uint8_t aresp[30];
    memset(aresp, 0, sizeof aresp);
    aresp[0] = 0x10u;
    memcpy(&aresp[4], k_sta, 6u);
    memcpy(&aresp[10], k_bssid, 6u);
    memcpy(&aresp[16], k_bssid, 6u);
    aresp[24] = 0x31u; /* capability */
    aresp[25] = 0x04u;
    aresp[28] = 0x01u; /* AID */
    aresp[29] = 0xC0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_assoc_resp(aresp, 30u, k_bssid, k_sta, &status));
    TEST_ASSERT_EQUAL_UINT16(0u, status);
    aresp[26] = 0x01u; /* status 1 */
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_assoc_resp(aresp, 30u, k_bssid, k_sta, &status));
    TEST_ASSERT_EQUAL_UINT16(1u, status);
    aresp[0] = 0x00u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_parse_assoc_resp(aresp, 30u, k_bssid, k_sta, &status));
}

static size_t ap_data_frame(const uint8_t *eapol, size_t eapol_len, uint8_t *out, size_t cap)
{
    static const uint8_t snap[8] = {0xAAu, 0xAAu, 0x03u, 0x00u,
                                    0x00u, 0x00u, 0x88u, 0x8Eu};
    if (cap < 24u + 8u + eapol_len) {
        return 0u;
    }
    memset(out, 0, 24u);
    out[0] = 0x08u; /* data */
    out[1] = 0x02u; /* FromDS=1, ToDS=0, non-QoS */
    memcpy(&out[4], k_sta, 6u);
    memcpy(&out[10], k_bssid, 6u);
    memcpy(&out[16], k_bssid, 6u);
    memcpy(&out[24], snap, 8u);
    memcpy(&out[32], eapol, eapol_len);
    return 32u + eapol_len;
}

static void test_data_frame_and_eap(void)
{
    uint8_t eapol[64];
    size_t n = wps_air_build_eapol_start(eapol, sizeof eapol);
    TEST_ASSERT_EQUAL_UINT(4u, n);
    static const uint8_t want_start[4] = {0x01u, 0x01u, 0x00u, 0x00u};
    TEST_ASSERT_EQUAL_MEMORY(want_start, eapol, 4u);

    uint8_t frame[128];
    size_t fn = wps_air_build_data_frame(k_bssid, k_sta, 0x0010u, eapol, n, frame,
                                         sizeof frame);
    TEST_ASSERT_EQUAL_UINT(36u, fn);
    TEST_ASSERT_EQUAL_HEX8(0x08u, frame[0]);
    TEST_ASSERT_EQUAL_HEX8(0x01u, frame[1]); /* ToDS=1, FromDS=0, non-QoS */
    TEST_ASSERT_EQUAL_MEMORY(k_bssid, &frame[4], 6u);
    TEST_ASSERT_EQUAL_MEMORY(k_sta, &frame[10], 6u);
    TEST_ASSERT_EQUAL_MEMORY(k_bssid, &frame[16], 6u);
    TEST_ASSERT_EQUAL_HEX8(0xAAu, frame[24]);
    TEST_ASSERT_EQUAL_HEX8(0xAAu, frame[25]);
    TEST_ASSERT_EQUAL_HEX8(0x03u, frame[26]);
    TEST_ASSERT_EQUAL_HEX8(0x88u, frame[30]);
    TEST_ASSERT_EQUAL_HEX8(0x8Eu, frame[31]);
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_data_frame(k_bssid, k_sta, 0u, eapol, n,
                                                        frame, 35u));

    /* EAP Response/Identity. */
    uint8_t id_env[64];
    size_t idn = wps_air_build_eap_identity(7u, (const uint8_t *)"AKN-One", 7u, id_env,
                                            sizeof id_env);
    TEST_ASSERT_EQUAL_UINT(16u, idn);
    TEST_ASSERT_EQUAL_HEX8(0x01u, id_env[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, id_env[1]);
    TEST_ASSERT_EQUAL_HEX8(12u, id_env[3]); /* EAP length = 5 + 7 */
    TEST_ASSERT_EQUAL_HEX8(0x02u, id_env[4]);
    TEST_ASSERT_EQUAL_HEX8(7u, id_env[5]);
    TEST_ASSERT_EQUAL_HEX8(0x01u, id_env[8]); /* identity */
    TEST_ASSERT_EQUAL_MEMORY("AKN-One", &id_env[9], 7u);

    /* EAP Expanded builder + parser round-trip. */
    uint8_t wsc[5] = {0x10u, 0x4Au, 0x00u, 0x01u, 0x10u};
    uint8_t exp_env[128];
    size_t expn = wps_air_build_eap_expanded(WPS_EAP_CODE_REQUEST, 9u, WPS_WSC_OPCODE_MSG,
                                             wsc, sizeof wsc, exp_env, sizeof exp_env);
    TEST_ASSERT_EQUAL_UINT(4u + 5u + 8u + 5u, expn);
    TEST_ASSERT_EQUAL_HEX8(WPS_EAP_TYPE_EXPANDED, exp_env[8]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, exp_env[9]);
    TEST_ASSERT_EQUAL_HEX8(0x37u, exp_env[10]);
    TEST_ASSERT_EQUAL_HEX8(0x2Au, exp_env[11]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, exp_env[12]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, exp_env[13]);
    TEST_ASSERT_EQUAL_HEX8(0x00u, exp_env[14]);
    TEST_ASSERT_EQUAL_HEX8(0x01u, exp_env[15]); /* Simple Config */
    TEST_ASSERT_EQUAL_HEX8(WPS_WSC_OPCODE_MSG, exp_env[16]);
    TEST_ASSERT_EQUAL_MEMORY(wsc, &exp_env[17], sizeof wsc);

    uint8_t apframe[256];
    size_t apn = ap_data_frame(exp_env, expn, apframe, sizeof apframe);
    wps_air_eap_t eap;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_eap_frame(apframe, apn, k_bssid, k_sta, &eap));
    TEST_ASSERT_EQUAL_HEX8(WPS_EAP_CODE_REQUEST, eap.eap_code);
    TEST_ASSERT_EQUAL_HEX8(9u, eap.eap_id);
    TEST_ASSERT_EQUAL_HEX8(WPS_EAP_TYPE_EXPANDED, eap.eap_type);
    TEST_ASSERT_TRUE(eap.is_wsc_expanded);
    TEST_ASSERT_EQUAL_HEX8(WPS_WSC_OPCODE_MSG, eap.wsc_opcode);
    TEST_ASSERT_EQUAL_UINT(sizeof wsc, eap.wsc_len);
    TEST_ASSERT_EQUAL_MEMORY(wsc, eap.wsc, sizeof wsc);

    /* EAP identity request parse. */
    uint8_t idreq[16];
    size_t irn = wps_air_build_eap_identity(3u, NULL, 0u, idreq, sizeof idreq);
    TEST_ASSERT_EQUAL_UINT(9u, irn);
    idreq[4] = WPS_EAP_CODE_REQUEST;
    uint8_t apid[64];
    size_t apidn = ap_data_frame(idreq, irn, apid, sizeof apid);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_eap_frame(apid, apidn, k_bssid, k_sta, &eap));
    TEST_ASSERT_EQUAL_HEX8(WPS_EAP_CODE_REQUEST, eap.eap_code);
    TEST_ASSERT_EQUAL_HEX8(WPS_EAP_TYPE_IDENTITY, eap.eap_type);
    TEST_ASSERT_EQUAL_UINT(0u, eap.identity_len);

    /* EAP-Failure builder/parser. */
    uint8_t fail_env[8];
    size_t fln = wps_air_build_eap_failure(11u, fail_env, sizeof fail_env);
    TEST_ASSERT_EQUAL_UINT(8u, fln);
    TEST_ASSERT_EQUAL_HEX8(WPS_EAP_CODE_FAILURE, fail_env[4]);
    uint8_t apfail[64];
    size_t apfln = ap_data_frame(fail_env, fln, apfail, sizeof apfail);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_eap_frame(apfail, apfln, k_bssid, k_sta, &eap));
    TEST_ASSERT_EQUAL_HEX8(WPS_EAP_CODE_FAILURE, eap.eap_code);
    TEST_ASSERT_EQUAL_HEX8(11u, eap.eap_id);

    /* Rejects: truncated, ToDS (wrong direction), QoS bit, bad SNAP, bad vendor. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_parse_eap_frame(apframe, 31u, k_bssid, k_sta, &eap));
    uint8_t bad[256];
    memcpy(bad, apframe, apn);
    bad[1] = 0x03u; /* ToDS + FromDS */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_parse_eap_frame(bad, apn, k_bssid, k_sta, &eap));
    memcpy(bad, apframe, apn);
    bad[30] = 0x81u; /* LLC not 0x888e */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_parse_eap_frame(bad, apn, k_bssid, k_sta, &eap));
    memcpy(bad, apframe, apn);
    bad[32 + 9] = 0x01u; /* vendor id byte 1 != 0x37 */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_parse_eap_frame(bad, apn, k_bssid, k_sta, &eap));
    /* EAPOL-Start frame parses as non-EAP type (ignored by the SM). */
    uint8_t start_env[8];
    size_t sn = wps_air_build_eapol_start(start_env, sizeof start_env);
    uint8_t apstart[64];
    size_t apsn = ap_data_frame(start_env, sn, apstart, sizeof apstart);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_eap_frame(apstart, apsn, k_bssid, k_sta, &eap));
    TEST_ASSERT_EQUAL_HEX8(WPS_DOT1X_TYPE_START, eap.status);
}

static void test_wsc_builders_and_parsers(void)
{
    wps_air_cfg_t cfg = make_cfg();
    wps_session_keys_t keys;
    memset(&keys, 0x33, sizeof keys);
    uint8_t nonce_e[16];
    uint8_t nonce_r[16];
    uint8_t es1[16];
    uint8_t es2[16];
    for (size_t i = 0u; i < 16u; i++) {
        nonce_e[i] = (uint8_t)(0x10u + i);
        nonce_r[i] = (uint8_t)(0x20u + i);
        es1[i] = (uint8_t)(0x30u + i);
        es2[i] = (uint8_t)(0x40u + i);
    }
    uint8_t pub_e[192];
    uint8_t pub_r[192];
    for (size_t i = 0u; i < 192u; i++) {
        pub_e[i] = (uint8_t)(i * 3u + 1u);
        pub_r[i] = (uint8_t)(i * 7u + 2u);
    }

    uint8_t msg[1024];
    size_t n = wps_air_build_m1(&cfg, nonce_e, pub_e, msg, sizeof msg);
    TEST_ASSERT_GREATER_THAN_UINT(300u, n);
    wps_air_wsc_t w;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(msg, n, &w));
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M1, w.msg_type);
    TEST_ASSERT_TRUE(w.has_nonce_e);
    TEST_ASSERT_EQUAL_MEMORY(nonce_e, w.nonce_e, 16u);
    TEST_ASSERT_TRUE(w.has_pub_r);
    TEST_ASSERT_EQUAL_MEMORY(pub_e, w.pub_r, 192u);
    wps_attr_list_t list;
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_parse(msg, n, &list));
    TEST_ASSERT_FALSE(list.duplicate);
    TEST_ASSERT_TRUE(wps_tlv_has_id(&list, WPS_ATTR_UUID_E));
    TEST_ASSERT_TRUE(wps_tlv_has_id(&list, WPS_ATTR_MAC_ADDRESS));
    TEST_ASSERT_TRUE(wps_tlv_has_id(&list, WPS_ATTR_CONFIG_METHODS));
    TEST_ASSERT_TRUE(wps_tlv_has_id(&list, WPS_ATTR_DEV_PASSWORD_ID));
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_m1(&cfg, nonce_e, pub_e, msg, 40u));
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_m1(NULL, nonce_e, pub_e, msg, sizeof msg));

    /* M3 with a fake previous message. */
    uint8_t prev[48];
    for (size_t i = 0u; i < sizeof prev; i++) {
        prev[i] = (uint8_t)(0x70u + i);
    }
    wps_air_msg_ctx_t ctx;
    memset(&ctx, 0, sizeof ctx);
    ctx.cfg = &cfg;
    ctx.keys = &keys;
    memcpy(ctx.nonce_e, nonce_e, 16u);
    memcpy(ctx.nonce_r, nonce_r, 16u);
    ctx.pub_e = pub_e;
    ctx.pub_r = pub_r;
    memcpy(ctx.e_snonce1, es1, 16u);
    memcpy(ctx.e_snonce2, es2, 16u);
    ctx.prev = prev;
    ctx.prev_len = sizeof prev;
    n = wps_air_build_m3(&ctx, (const uint8_t *)"12345670", 8u, msg, sizeof msg);
    TEST_ASSERT_GREATER_THAN_UINT(0u, n);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(msg, n, &w));
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M3, w.msg_type);
    TEST_ASSERT_TRUE(w.has_nonce_r);
    TEST_ASSERT_EQUAL_MEMORY(nonce_r, w.nonce_r, 16u);
    TEST_ASSERT_TRUE(w.has_authenticator);
    uint8_t auth[8];
    wps_authenticator(keys.authkey, prev, sizeof prev, msg, w.auth_prefix_len, auth);
    TEST_ASSERT_EQUAL_MEMORY(auth, w.authenticator, 8u);
    /* E-Hash attributes exist with 32 octets and match PSK derivation. */
    uint8_t psk1[16];
    uint8_t psk2[16];
    TEST_ASSERT_TRUE(akn_wps_derive_psk(keys.authkey, (const uint8_t *)"12345670", 8u, psk1,
                                    psk2));
    uint8_t h1[32];
    TEST_ASSERT_TRUE(wps_hash(keys.authkey, es1, psk1, pub_e, 192u, pub_r, 192u, h1));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_parse(msg, n, &list));
    const wps_attr_t *eh1 = wps_tlv_find(&list, WPS_ATTR_E_HASH1);
    TEST_ASSERT_NOT_NULL(eh1);
    TEST_ASSERT_EQUAL_UINT16(32u, eh1->len);
    TEST_ASSERT_EQUAL_MEMORY(h1, wps_tlv_value(msg, eh1), 32u);
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_m3(&ctx, (const uint8_t *)"1234567", 7u, msg,
                                                10u));

    /* M5 round-trip via decrypt + KWA. */
    ctx.prev = msg; /* dummy previous */
    ctx.prev_len = 16u;
    uint8_t m5[512];
    size_t m5n = wps_air_build_m5(&ctx, es1, m5, sizeof m5);
    TEST_ASSERT_GREATER_THAN_UINT(0u, m5n);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(m5, m5n, &w));
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M5, w.msg_type);
    TEST_ASSERT_TRUE(w.has_enc);
    uint8_t plain[256];
    size_t plain_len = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_decrypt_settings(&keys, w.enc, w.enc_len, plain,
                                                       sizeof plain, &plain_len));
    wps_attr_list_t plist;
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_parse(plain, plain_len, &plist));
    uint8_t got_snonce[16];
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_nonce(plain, &plist, WPS_ATTR_E_SNONCE1, got_snonce));
    TEST_ASSERT_EQUAL_MEMORY(es1, got_snonce, 16u);
    TEST_ASSERT_TRUE(wps_tlv_has_id(&plist, WPS_ATTR_KEY_WRAP_AUTH));

    /* M7 with settings included. */
    cfg.include_m7_settings = true;
    memcpy(cfg.network_key, "secret-key-123", 14u);
    cfg.network_key_len = 14u;
    uint8_t m7[512];
    size_t m7n = wps_air_build_m7(&ctx, es2, m7, sizeof m7);
    TEST_ASSERT_GREATER_THAN_UINT(0u, m7n);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(m7, m7n, &w));
    TEST_ASSERT_EQUAL_HEX8(WPS_MSGTYPE_M7, w.msg_type);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_decrypt_settings(&keys, w.enc, w.enc_len, plain,
                                                       sizeof plain, &plain_len));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_parse(plain, plain_len, &plist));
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_nonce(plain, &plist, WPS_ATTR_E_SNONCE2, got_snonce));
    TEST_ASSERT_EQUAL_MEMORY(es2, got_snonce, 16u);
    const uint8_t *ssid = NULL;
    size_t ssid_len = 0u;
    TEST_ASSERT_EQUAL(AKN_OK, wps_get_bytes(plain, &plist, WPS_ATTR_SSID, 32u, &ssid,
                                            &ssid_len));
    TEST_ASSERT_EQUAL_UINT(7u, ssid_len);
    TEST_ASSERT_EQUAL_MEMORY("AKN-Lab", ssid, 7u);
    TEST_ASSERT_TRUE(wps_tlv_has_id(&plist, WPS_ATTR_AUTH_TYPE));
    TEST_ASSERT_TRUE(wps_tlv_has_id(&plist, WPS_ATTR_ENCR_TYPE));
    TEST_ASSERT_TRUE(wps_tlv_has_id(&plist, WPS_ATTR_NETWORK_KEY));

    /* Tampered encrypted settings fail KWA/decrypt. */
    w.enc[w.enc_len - 1u] ^= 0x01u;
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      wps_air_decrypt_settings(&keys, w.enc, w.enc_len, plain, sizeof plain,
                                               &plain_len));

    /* ACK / NACK / Done payloads. */
    uint8_t simple[128];
    size_t sn = wps_air_build_wsc_nack(nonce_e, nonce_r, 15u, simple, sizeof simple);
    TEST_ASSERT_GREATER_THAN_UINT(0u, sn);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_nack(simple, sn, &w));
    TEST_ASSERT_TRUE(w.has_nonce_e && w.has_nonce_r && w.has_config_error);
    TEST_ASSERT_EQUAL_UINT16(15u, w.config_error);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_ack(simple, sn, &w));
    sn = wps_air_build_wsc_ack(nonce_e, nonce_r, simple, sizeof simple);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_ack(simple, sn, &w));
    sn = wps_air_build_wsc_done(nonce_e, nonce_r, simple, sizeof simple);
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_done(simple, sn, &w));
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_wsc_ack(NULL, nonce_r, simple, sizeof simple));
}

static void test_wsc_parser_rejects(void)
{
    wps_air_cfg_t cfg = make_cfg();
    uint8_t nonce_e[16];
    uint8_t nonce_r[16];
    memset(nonce_e, 0x11, sizeof nonce_e);
    memset(nonce_r, 0x22, sizeof nonce_r);
    uint8_t pub[192];
    memset(pub, 0x44, sizeof pub);
    uint8_t msg[1024];
    size_t n = wps_air_build_m1(&cfg, nonce_e, pub, msg, sizeof msg);
    wps_air_wsc_t w;
    /* Truncated frames (headers and values cut mid-TLV) are rejected. */
    static const size_t cuts[] = {3u, 9u, 29u, 41u, 59u, 100u, 255u};
    for (size_t i = 0u; i < sizeof cuts / sizeof cuts[0]; i++) {
        TEST_ASSERT_NOT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(msg, cuts[i], &w));
    }
    TEST_ASSERT_NOT_EQUAL(AKN_OK, wps_air_parse_wsc_msg(msg, n - 1u, &w));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_wsc_msg(NULL, 4u, &w));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_wsc_msg(msg, n, NULL));
    /* Duplicate attribute ID refused. */
    uint8_t dup[32];
    wps_builder_t b;
    TEST_ASSERT_TRUE(wps_builder_init(&b, dup, sizeof dup));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M2));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_wsc_msg(dup, b.len, &w));
    /* Unknown message type refused; bad version refused. */
    TEST_ASSERT_TRUE(wps_builder_init(&b, dup, sizeof dup));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, 0x77u));
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, wps_air_parse_wsc_msg(dup, b.len, &w));
    TEST_ASSERT_TRUE(wps_builder_init(&b, dup, sizeof dup));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, 0x30u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_ACK));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_wsc_msg(dup, b.len, &w));

    /* M2 requires nonce pair, UUID-R, public key and authenticator. */
    uint8_t m2[640];
    TEST_ASSERT_TRUE(wps_builder_init(&b, m2, sizeof m2));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M2));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENROLLEE_NONCE, nonce_e, 16u));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_REGISTRAR_NONCE, nonce_r, 16u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_m2(m2, b.len, &w));
    /* Public key with 191 octets refused in generic parse. */
    TEST_ASSERT_TRUE(wps_builder_init(&b, m2, sizeof m2));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M2));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_PUBLIC_KEY, pub, 191u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_wsc_msg(m2, b.len, &w));
    /* Encrypted Settings over the cap refused. */
    uint8_t huge[600];
    memset(huge, 0xAA, sizeof huge);
    TEST_ASSERT_TRUE(wps_builder_init(&b, m2, sizeof m2));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_MSG_TYPE, WPS_MSGTYPE_M6));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_ENCRYPTED_SETTINGS, huge,
                                          WPS_AIR_MAX_ENC + 1u));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_wsc_msg(m2, b.len, &w));
}

static void test_credential_codec(void)
{
    wps_air_credential_t cred;
    memset(&cred, 0, sizeof cred);
    memcpy(cred.ssid, "AKN-Lab", 7u);
    cred.ssid_len = 7u;
    memcpy(cred.network_key, "super-secret-key-1234", 21u);
    cred.network_key_len = 21u;
    cred.auth_type = 0x0020u;
    cred.has_auth_type = true;
    cred.encr_type = 0x0008u;
    cred.has_encr_type = true;
    memcpy(cred.bssid, k_bssid, 6u);
    cred.has_bssid = true;
    uint8_t value[128];
    size_t n = wps_air_build_credential(&cred, value, sizeof value);
    TEST_ASSERT_GREATER_THAN_UINT(0u, n);

    wps_air_credential_t parsed;
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_parse_credential(value, n, &parsed));
    TEST_ASSERT_EQUAL_UINT8(7u, parsed.ssid_len);
    TEST_ASSERT_EQUAL_MEMORY("AKN-Lab", parsed.ssid, 7u);
    TEST_ASSERT_EQUAL_UINT8(21u, parsed.network_key_len);
    TEST_ASSERT_EQUAL_MEMORY("super-secret-key-1234", parsed.network_key, 21u);
    TEST_ASSERT_TRUE(parsed.has_auth_type);
    TEST_ASSERT_EQUAL_HEX16(0x0020u, parsed.auth_type);
    TEST_ASSERT_TRUE(parsed.has_encr_type);
    TEST_ASSERT_EQUAL_HEX16(0x0008u, parsed.encr_type);
    TEST_ASSERT_TRUE(parsed.has_bssid);
    TEST_ASSERT_EQUAL_MEMORY(k_bssid, parsed.bssid, 6u);

    /* Missing required fields rejected; truncation rejected. */
    wps_air_credential_t bad = cred;
    bad.ssid_len = 0u;
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_credential(&bad, value, sizeof value));
    bad = cred;
    bad.network_key_len = 0u;
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_credential(&bad, value, sizeof value));
    TEST_ASSERT_EQUAL_UINT(0u, wps_air_build_credential(&cred, value, 4u));
    n = wps_air_build_credential(&cred, value, sizeof value);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_credential(value, n - 3u, &parsed));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, wps_air_parse_credential(NULL, n, &parsed));

    /* Extract from a decrypted settings blob (Credential 0x100E nested). */
    uint8_t blob[192];
    wps_builder_t b;
    TEST_ASSERT_TRUE(wps_builder_init(&b, blob, sizeof blob));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put(&b, WPS_ATTR_CREDENTIAL, value, n));
    TEST_ASSERT_EQUAL(AKN_OK, wps_air_extract_credential(blob, b.len, &parsed));
    TEST_ASSERT_EQUAL_MEMORY("AKN-Lab", parsed.ssid, 7u);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, wps_air_extract_credential(blob, 0u, &parsed));
    uint8_t nocred[16];
    TEST_ASSERT_TRUE(wps_builder_init(&b, nocred, sizeof nocred));
    TEST_ASSERT_EQUAL(AKN_OK, wps_tlv_put_u8(&b, WPS_ATTR_VERSION, WPS_VERSION_1_0));
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, wps_air_extract_credential(nocred, b.len, &parsed));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_cfg_and_80211_builders);
    RUN_TEST(test_data_frame_and_eap);
    RUN_TEST(test_wsc_builders_and_parsers);
    RUN_TEST(test_wsc_parser_rejects);
    RUN_TEST(test_credential_codec);
    return UNITY_END();
}
