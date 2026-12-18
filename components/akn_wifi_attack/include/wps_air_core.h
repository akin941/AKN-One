/*
 * wps_air_core.h — pure WPS on-air registration engine (TASKS.md AKN-0028,
 * ADR-0081). No ESP-IDF header, no clock, no I/O and no logging: timestamps,
 * random octets and frame transmission arrive through callbacks.
 *
 * Layers:
 *   - 802.11: auth request / auth response parse, assoc request (SSID, rates,
 *     WSC Request Type IE) / assoc response parse, non-QoS data frames with
 *     LLC/SNAP 0x888e (TX ToDS=1/FromDS=0, RX FromDS=1).
 *   - EAPOL/EAP: EAPOL-Start, EAP-Response/Identity, EAP-Response Expanded
 *     (00:37:2A Simple Config 0x00000001 + opcode), EAP-Request parse and
 *     EAP-Failure/Success parse.
 *   - WSC: Enrollee M1/M3/M5/M7 builders (E-Hash1/2, E-SNonce1/2, Encrypted
 *     Settings, Key Wrap Auth, Authenticator) and Registrar M2/M4/M6/M8 +
 *     WSC ACK/NACK/Done parsers; Credential extraction from M8.
 *   - Bounded attempt state machine: IDLE -> AUTH -> ASSOC -> EAPOL_START ->
 *     IDENTITY -> M1_SENT -> M3_SENT -> M5_SENT -> M7_SENT -> DONE, with
 *     outcomes (SUCCESS, HALF_FOUND, PIN_FAILED, AP_LOCKED, TIMEOUT, ERROR,
 *     STOPPED), 3 TX retries per step, <= 5 s per PIN attempt and stop from
 *     any state. PIN/key material is never logged and the report returns
 *     PIN/SSID/PSK only on success.
 *
 * Protocol flow follows the WSC Enrollee as implemented by hostap/reaver
 * (BSD reference; clean independent implementation).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "wps_core.h"
#include "wps_crypto.h"
#include "wps_dh.h"
#include "wps_pin.h"

#define WPS_AIR_MAX_FRAME          1024u
#define WPS_AIR_MAX_ENC            512u
#define WPS_AIR_LAST_MSG_MAX       512u
#define WPS_AIR_MAX_RETRIES        3u
#define WPS_AIR_RETRY_INTERVAL_US  600000u  /* 600 ms between retransmits */
#define WPS_AIR_ATTEMPT_TIMEOUT_US 5000000u /* 5 s per PIN attempt */

/* WSC opcodes carried in EAP-Expanded Simple Config. */
#define WPS_WSC_OPCODE_START 0x01u
#define WPS_WSC_OPCODE_MSG   0x02u
#define WPS_WSC_OPCODE_ACK   0x03u
#define WPS_WSC_OPCODE_NACK  0x04u
#define WPS_WSC_OPCODE_DONE  0x05u

/* 802.1X / EAP constants. */
#define WPS_DOT1X_VERSION     0x01u
#define WPS_DOT1X_TYPE_EAP    0x00u
#define WPS_DOT1X_TYPE_START  0x01u
#define WPS_EAP_CODE_REQUEST  0x01u
#define WPS_EAP_CODE_RESPONSE 0x02u
#define WPS_EAP_CODE_SUCCESS  0x03u
#define WPS_EAP_CODE_FAILURE  0x04u
#define WPS_EAP_TYPE_IDENTITY 0x01u
#define WPS_EAP_TYPE_EXPANDED 0xFEu
#define WPS_EAP_VENDOR_0      0x00u
#define WPS_EAP_VENDOR_1      0x37u
#define WPS_EAP_VENDOR_2      0x2Au
#define WPS_EAP_SIMPLE_CONFIG 0x00000001u
#define WPS_EAP_IDENTITY_MAX  32u

/* 802.11 helpers. */
#define WPS_DOT11_HDR_LEN     24u
#define WPS_DOT11_SEQ_STEP    0x0010u
#define WPS_DOT11_SUBTYPE_AUTH  0x00B0u
#define WPS_DOT11_SUBTYPE_ASSOC_REQ 0x0000u
#define WPS_DOT11_SUBTYPE_ASSOC_RESP 0x0010u
#define WPS_DOT11_FC_DATA_TODS 0x0108u /* data, ToDS=1, FromDS=0, non-QoS */
#define WPS_DOT11_FC_DATA_FROMDS 0x0208u /* data, ToDS=0, FromDS=1, non-QoS */

/* WSC configuration error: AP Setup Locked (WSC_CFG_SETUP_LOCKED). */
#define WPS_CFG_ERROR_SETUP_LOCKED 15u

typedef struct {
    uint8_t bssid[WPS_MAC_LEN];     /* target AP BSSID */
    uint8_t sta_mac[WPS_MAC_LEN];   /* own station MAC */
    uint8_t ssid[32];               /* target AP SSID (assoc request) */
    uint8_t ssid_len;
    uint8_t uuid_e[WPS_UUID_LEN];   /* Enrollee UUID */
    uint8_t version;                /* WSC version: 0 maps to 0x10 */
    uint16_t seq_init;              /* initial 802.11 sequence control */
    bool first_half_only;           /* split-PIN FIRST phase: stop at M4 */
    bool include_m7_settings;       /* include SSID/auth/encr/key in M7 plain */
    uint16_t auth_type;             /* default 0x0020 WPA2-PSK */
    uint16_t encr_type;             /* default 0x0008 AES */
    uint8_t network_key[64];        /* optional M7 key (when requested) */
    uint8_t network_key_len;
} wps_air_cfg_t;

typedef akn_err_t (*wps_air_tx_fn)(void *ctx, const uint8_t *frame, size_t len);

/* Fill cfg defaults for the given addresses/SSID. */
void wps_air_cfg_default(wps_air_cfg_t *cfg, const uint8_t bssid[WPS_MAC_LEN],
                         const uint8_t sta_mac[WPS_MAC_LEN], const uint8_t *ssid,
                         size_t ssid_len);

/* --- 802.11 frame builders / parsers ------------------------------------ */

/* 24-octet management header (addr1 = BSSID, addr2 = STA, addr3 = BSSID). */
size_t wps_air_dot11_mgmt_header(uint16_t fc, const uint8_t bssid[WPS_MAC_LEN],
                                 const uint8_t sta_mac[WPS_MAC_LEN], uint16_t seq_ctrl,
                                 uint8_t *out, size_t cap);
/* Auth request: open system, sequence 1 (6-octet body). */
size_t wps_air_build_auth_req(const wps_air_cfg_t *cfg, uint16_t seq_ctrl, uint8_t *out,
                              size_t cap);
/* Assoc request: capability + listen interval + SSID + rates (1/2/5.5/11 and
 * 6/9/12/18/24/36/48/54) + WSC Request Type IE (DD 0E 00 50 F2 04 ...). */
size_t wps_air_build_assoc_req(const wps_air_cfg_t *cfg, uint16_t seq_ctrl, uint8_t *out,
                               size_t cap);

/* Parse auth response status (0 = success). Rejects short/foreign frames. */
akn_err_t wps_air_parse_auth_resp(const uint8_t *frame, size_t len,
                                  const uint8_t bssid[WPS_MAC_LEN],
                                  const uint8_t sta_mac[WPS_MAC_LEN], uint16_t *status);
/* Parse assoc response status (0 = success). */
akn_err_t wps_air_parse_assoc_resp(const uint8_t *frame, size_t len,
                                   const uint8_t bssid[WPS_MAC_LEN],
                                   const uint8_t sta_mac[WPS_MAC_LEN], uint16_t *status);

/* Wrap an EAPOL packet in a non-QoS 802.11 data frame (ToDS=1, FromDS=0,
 * addr1/addr3 = BSSID, addr2 = STA) + LLC/SNAP 88 8E. */
size_t wps_air_build_data_frame(const uint8_t bssid[WPS_MAC_LEN],
                                const uint8_t sta_mac[WPS_MAC_LEN], uint16_t seq_ctrl,
                                const uint8_t *eapol, size_t eapol_len, uint8_t *out,
                                size_t cap);

/* --- EAPOL/EAP builders / parser ---------------------------------------- */

/* 802.1X EAPOL-Start: version 1, type 1, length 0 (4 octets). */
size_t wps_air_build_eapol_start(uint8_t *out, size_t cap);
/* 802.1X EAP-Response/Identity (code 2, type 1). identity may be NULL/0. */
size_t wps_air_build_eap_identity(uint8_t eap_id, const uint8_t *identity,
                                  size_t identity_len, uint8_t *out, size_t cap);
/* 802.1X + EAP Expanded (code = response/request) + WFA Simple Config
 * (00 37 2A, 0x00000001) + opcode + WSC payload. */
size_t wps_air_build_eap_expanded(uint8_t eap_code, uint8_t eap_id, uint8_t opcode,
                                  const uint8_t *wsc, size_t wsc_len, uint8_t *out,
                                  size_t cap);
/* 802.1X + EAP-Failure (code 4, length 4). */
size_t wps_air_build_eap_failure(uint8_t eap_id, uint8_t *out, size_t cap);

typedef struct {
    uint16_t status;      /* auth/assoc status */
    uint8_t eap_code;
    uint8_t eap_id;
    uint8_t eap_type;
    bool is_wsc_expanded; /* vendor 00:37:2A + type 1 Simple Config */
    uint8_t wsc_opcode;
    const uint8_t *wsc;   /* WSC payload view inside the frame */
    size_t wsc_len;
    const uint8_t *identity;
    size_t identity_len;
} wps_air_eap_t;

/* Parse a FromDS=1 non-QoS data frame from the AP carrying LLC/SNAP 888e
 * and an EAPOL/EAP packet. Views point into `frame`. */
akn_err_t wps_air_parse_eap_frame(const uint8_t *frame, size_t len,
                                  const uint8_t bssid[WPS_MAC_LEN],
                                  const uint8_t sta_mac[WPS_MAC_LEN], wps_air_eap_t *out);

/* --- WSC message builders ----------------------------------------------- */

typedef struct {
    const wps_air_cfg_t *cfg;
    const wps_session_keys_t *keys;
    uint8_t nonce_e[WPS_NONCE_LEN];
    uint8_t nonce_r[WPS_NONCE_LEN];
    const uint8_t *pub_e; /* PK_E, 192 octets */
    const uint8_t *pub_r; /* PK_R, 192 octets */
    uint8_t e_snonce1[WPS_SECRET_NONCE_LEN];
    uint8_t e_snonce2[WPS_SECRET_NONCE_LEN];
    const uint8_t *prev; /* previous WSC message for Authenticator */
    size_t prev_len;
} wps_air_msg_ctx_t;

/* M1: Version, MsgType, UUID-E, MAC, Enrollee Nonce, Public Key, auth/encr/
 * conn flags, config methods, WPS state, device attrs, RF bands, assoc state,
 * device password id, config error. */
size_t wps_air_build_m1(const wps_air_cfg_t *cfg, const uint8_t nonce_e[WPS_NONCE_LEN],
                        const uint8_t pub_e[WPS_DH_PUBKEY_LEN], uint8_t *out, size_t cap);
/* M3: Version, MsgType=M3, Registrar Nonce, E-Hash1, E-Hash2, Authenticator.
 * Derives PSK1/PSK2 from keys->authkey and the 8-digit PIN. */
size_t wps_air_build_m3(const wps_air_msg_ctx_t *m, const uint8_t *pin, size_t pin_len,
                        uint8_t *out, size_t cap);
/* M5: Version, MsgType=M5, Registrar Nonce, Encrypted Settings{E-SNonce1,
 * Key Wrap Auth}, Authenticator. */
size_t wps_air_build_m5(const wps_air_msg_ctx_t *m, const uint8_t e_snonce1[16],
                        uint8_t *out, size_t cap);
/* M7: Version, MsgType=M7, Registrar Nonce, Encrypted Settings{E-SNonce2,
 * optional SSID/Auth/Encr/Network Key when cfg->include_m7_settings,
 * Key Wrap Auth}, Authenticator. */
size_t wps_air_build_m7(const wps_air_msg_ctx_t *m, const uint8_t e_snonce2[16],
                        uint8_t *out, size_t cap);

/* WSC_ACK / WSC_NACK / WSC_Done payloads (Version, MsgType, Enrollee Nonce,
 * Registrar Nonce [, Config Error for NACK]). */
size_t wps_air_build_wsc_ack(const uint8_t nonce_e[16], const uint8_t nonce_r[16],
                             uint8_t *out, size_t cap);
size_t wps_air_build_wsc_nack(const uint8_t nonce_e[16], const uint8_t nonce_r[16],
                              uint16_t config_error, uint8_t *out, size_t cap);
size_t wps_air_build_wsc_done(const uint8_t nonce_e[16], const uint8_t nonce_r[16],
                              uint8_t *out, size_t cap);

/* --- WSC message parsers ------------------------------------------------ */

typedef struct {
    uint8_t msg_type;
    uint8_t nonce_e[WPS_NONCE_LEN];
    bool has_nonce_e;
    uint8_t nonce_r[WPS_NONCE_LEN];
    bool has_nonce_r;
    uint8_t uuid_r[WPS_UUID_LEN];
    bool has_uuid_r;
    uint8_t pub_r[WPS_DH_PUBKEY_LEN];
    bool has_pub_r;
    uint8_t r_hash1[WPS_SHA256_LEN];
    uint8_t r_hash2[WPS_SHA256_LEN];
    bool has_r_hash1;
    bool has_r_hash2;
    uint8_t enc[WPS_AIR_MAX_ENC];
    size_t enc_len;
    bool has_enc;
    uint8_t authenticator[WPS_AUTHENTICATOR_LEN];
    bool has_authenticator;
    size_t auth_prefix_len; /* payload prefix length covered by Authenticator */
    uint16_t config_error;
    bool has_config_error;
} wps_air_wsc_t;

/* Generic parse: no duplicate TLVs, valid version, known message type,
 * fixed-size fields validated; copies enc and authenticator. */
akn_err_t wps_air_parse_wsc_msg(const uint8_t *payload, size_t len, wps_air_wsc_t *out);

/* Expected-message parsers (validate message type and required fields):
 * M2: Enrollee+Registrar Nonce, Public Key (192), UUID-R, Authenticator,
 *     optional Encrypted Settings (M2D).
 * M4: Enrollee Nonce, R-Hash1/2 (32), Encrypted Settings, Authenticator.
 * M6: Enrollee Nonce, Encrypted Settings, Authenticator.
 * M8: Enrollee Nonce, Encrypted Settings, Authenticator.
 * ACK/NACK/Done: nonces; NACK has Config Error. */
akn_err_t wps_air_parse_m2(const uint8_t *payload, size_t len, wps_air_wsc_t *out);
akn_err_t wps_air_parse_m4(const uint8_t *payload, size_t len, wps_air_wsc_t *out);
akn_err_t wps_air_parse_m6(const uint8_t *payload, size_t len, wps_air_wsc_t *out);
akn_err_t wps_air_parse_m8(const uint8_t *payload, size_t len, wps_air_wsc_t *out);
akn_err_t wps_air_parse_ack(const uint8_t *payload, size_t len, wps_air_wsc_t *out);
akn_err_t wps_air_parse_nack(const uint8_t *payload, size_t len, wps_air_wsc_t *out);
akn_err_t wps_air_parse_done(const uint8_t *payload, size_t len, wps_air_wsc_t *out);

/*
 * Decrypt WPS Encrypted Settings with keys->keywrapkey, verify the Key Wrap
 * Authenticator term (HMAC-SHA256(KeyWrapKey, plain prefix before the KWA
 * attribute), first 8 octets) and copy the plaintext attributes.
 */
akn_err_t wps_air_decrypt_settings(const wps_session_keys_t *keys, const uint8_t *enc,
                                   size_t enc_len, uint8_t *plain, size_t cap,
                                   size_t *plain_len);

typedef struct {
    uint8_t ssid[32];
    uint8_t ssid_len;
    uint8_t network_key[64];
    uint8_t network_key_len;
    uint16_t auth_type;
    bool has_auth_type;
    uint16_t encr_type;
    bool has_encr_type;
    uint8_t bssid[WPS_MAC_LEN];
    bool has_bssid;
} wps_air_credential_t;

/* Parse a Credential attribute value (nested TLVs: SSID, Network Key, Auth
 * Type, Encr Type, MAC Address). */
akn_err_t wps_air_parse_credential(const uint8_t *value, size_t len,
                                   wps_air_credential_t *out);
/* Find the first Credential attribute in a decrypted settings TLV blob. */
akn_err_t wps_air_extract_credential(const uint8_t *plain, size_t len,
                                     wps_air_credential_t *out);
/* Build a Credential attribute value from fields (for tests / fake APs). */
size_t wps_air_build_credential(const wps_air_credential_t *cred, uint8_t *out,
                                size_t cap);

/* --- Bounded attempt state machine -------------------------------------- */

typedef enum {
    WPS_AIR_STATE_IDLE = 0,
    WPS_AIR_STATE_AUTH,
    WPS_AIR_STATE_ASSOC,
    WPS_AIR_STATE_EAPOL_START,
    WPS_AIR_STATE_IDENTITY,
    WPS_AIR_STATE_M1_SENT,
    WPS_AIR_STATE_M3_SENT,
    WPS_AIR_STATE_M5_SENT,
    WPS_AIR_STATE_M7_SENT,
    WPS_AIR_STATE_DONE,
    WPS_AIR_STATE_FAILED,
    WPS_AIR_STATE_STOPPED,
} wps_air_state_t;

typedef enum {
    WPS_AIR_OUTCOME_NONE = 0,
    WPS_AIR_OUTCOME_SUCCESS,
    WPS_AIR_OUTCOME_HALF_FOUND,
    WPS_AIR_OUTCOME_PIN_FAILED,
    WPS_AIR_OUTCOME_AP_LOCKED,
    WPS_AIR_OUTCOME_TIMEOUT,
    WPS_AIR_OUTCOME_ERROR,
    WPS_AIR_OUTCOME_STOPPED,
} wps_air_outcome_t;

typedef enum {
    WPS_AIR_REASON_NONE = 0,
    WPS_AIR_REASON_NACK,
    WPS_AIR_REASON_EAP_FAILURE,
    WPS_AIR_REASON_R_HASH_MISMATCH,
    WPS_AIR_REASON_CONFIG_ERROR,
    WPS_AIR_REASON_TIMEOUT,
    WPS_AIR_REASON_TX,
    WPS_AIR_REASON_RNG,
    WPS_AIR_REASON_CRYPTO,
    WPS_AIR_REASON_AUTHENTICATOR,
    WPS_AIR_REASON_MALFORMED,
    WPS_AIR_REASON_STATUS,
    WPS_AIR_REASON_CREDENTIAL,
    WPS_AIR_REASON_STOPPED,
} wps_air_fail_reason_t;

typedef struct {
    wps_air_state_t state;
    wps_air_outcome_t outcome;
    wps_air_fail_reason_t reason;
    uint16_t auth_type; /* only on success */
    uint16_t encr_type; /* only on success */
    uint8_t pin[9];     /* only on success */
    uint8_t ssid[33];   /* only on success, NUL-terminated */
    uint8_t ssid_len;
    uint8_t psk[65];    /* Credential Network Key, only on success */
    uint8_t psk_len;
    uint32_t tx_frames;
    uint32_t tx_errors;
    uint32_t retries;
    uint32_t rx_frames;
    uint32_t rx_bad;
    uint32_t transitions;
    uint64_t elapsed_us;
} wps_air_report_t;

typedef struct {
    wps_air_cfg_t cfg;
    wps_air_state_t state;
    wps_air_outcome_t outcome;
    wps_air_fail_reason_t reason;
    wps_rng_fn rng;
    void *rng_ctx;
    wps_air_tx_fn tx;
    void *tx_ctx;
    char pin[WPS_PIN_LEN + 1u];
    uint8_t nonce_e[WPS_NONCE_LEN];
    uint8_t nonce_r[WPS_NONCE_LEN];
    uint8_t e_snonce1[WPS_SECRET_NONCE_LEN];
    uint8_t e_snonce2[WPS_SECRET_NONCE_LEN];
    uint8_t r_snonce1[WPS_SECRET_NONCE_LEN];
    uint8_t r_snonce2[WPS_SECRET_NONCE_LEN];
    uint8_t r_hash1[WPS_SHA256_LEN];
    uint8_t r_hash2[WPS_SHA256_LEN];
    bool have_r_hash;
    uint8_t priv[WPS_DH_PRIV_LEN];
    uint8_t pub_e[WPS_DH_PUBKEY_LEN];
    uint8_t pub_r[WPS_DH_PUBKEY_LEN];
    wps_session_keys_t keys;
    uint8_t last_msg[WPS_AIR_LAST_MSG_MAX];
    size_t last_msg_len;
    uint8_t tx_buf[WPS_AIR_MAX_FRAME];
    size_t tx_len;
    uint16_t seq;
    uint8_t eap_id;
    uint8_t step_retries;
    bool step_tx_ok;
    uint64_t started_us;
    uint64_t last_us;
    uint64_t step_sent_us;
    wps_air_credential_t cred;
    bool have_cred;
    uint32_t tx_frames;
    uint32_t tx_errors;
    uint32_t retries;
    uint32_t rx_frames;
    uint32_t rx_bad;
    uint32_t transitions;
} wps_air_t;

void wps_air_init(wps_air_t *air);

/*
 * Start one PIN attempt: validates cfg/pin/callbacks, copies cfg, generates
 * the Enrollee Nonce and the DH group 5 keypair via rng, then transmits the
 * open-system auth request and enters AUTH. Returns AKN_ERR_INVALID_ARG for
 * bad arguments/PIN/SSID, AKN_ERR_STATE unless IDLE/terminal, AKN_ERR_IO if
 * the RNG fails (a failed first transmit is counted and retried by tick).
 */
akn_err_t wps_air_start(wps_air_t *air, const wps_air_cfg_t *cfg, const char *pin,
                        uint64_t now_us, wps_rng_fn rng, void *rng_ctx, wps_air_tx_fn tx,
                        void *tx_ctx);

/* Feed one received 802.11 frame. Foreign/unrelated frames are ignored.
 * Returns AKN_OK when consumed or ignored; AKN_ERR_INVALID_ARG for unusable
 * arguments or malformed expected frames (counted in rx_bad, state kept). */
akn_err_t wps_air_on_rx(wps_air_t *air, const uint8_t *frame, size_t len, uint64_t now_us);

/* Advance timers: retransmit the current step up to 3 times, enforce the 5 s
 * overall attempt deadline. Returns AKN_ERR_INVALID_ARG for NULL/backwards
 * time; AKN_OK otherwise. */
akn_err_t wps_air_tick(wps_air_t *air, uint64_t now_us);

/* Stop from any state: STOPPED outcome, no further TX/RX, key material zeroed. */
void wps_air_stop(wps_air_t *air, uint64_t now_us);

/* Snapshot state/counters; PIN/SSID/PSK fields are filled only on success. */
void wps_air_report(const wps_air_t *air, wps_air_report_t *out);

bool wps_air_terminal(const wps_air_t *air);

/*
 * Map an attempt report onto the wps_pin scanner result: SUCCESS -> FOUND,
 * HALF_FOUND -> HALF_FOUND, PIN_FAILED/TIMEOUT -> FAILED (failure count and
 * backoff/lockout policy in wps_pin.c), AP_LOCKED -> FAILED with
 * *ap_lockout = true (caller calls wps_scan_ap_lockout()), ERROR/STOPPED/
 * NONE -> ERROR.
 */
void wps_air_scan_feedback(const wps_air_report_t *report, wps_send_result_t *send_result,
                           bool *ap_lockout);

const char *wps_air_state_str(wps_air_state_t state);
const char *wps_air_outcome_str(wps_air_outcome_t outcome);
const char *wps_air_reason_str(wps_air_fail_reason_t reason);
