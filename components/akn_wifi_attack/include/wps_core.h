/*
 * wps_core.h — pure WSC/WPS attribute codec and message classification
 * (TASKS.md AKN-0027, ADR-0075). No ESP-IDF header, no crypto, no I/O and no
 * clock: EAPOL-WSC transport framing, DH/AES/HMAC and the on-air port belong
 * to AKN-0028. This core owns the byte layouts shared by host tests and the
 * future port:
 *
 *  - WSC vendor IE: EID 0xDD, length, OUI 00:50:F2, OUI type 0x04, payload;
 *  - WSC attribute TLV: big-endian type (2 octets), length (2 octets), value;
 *  - bounded encoder (attribute put with capacity checks, no partial writes),
 *    parser (bounds checks, truncated-TLV rejection, unknown attributes kept
 *    with id/len/offset, duplicate-id detection) and safe field readers;
 *  - M1..M8 (and M2D/ACK/NACK/MSG/Done) classification and validation through
 *    the Message Type attribute (0x1022), plus M1/M2 skeleton builders;
 *  - Encrypted Settings (0x100F), Public Key, nonces and credentials travel
 *    as raw opaque blobs — no key derivation, encryption or authentication is
 *    performed here.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/* WSC vendor IE (802.11 information element 0xDD + OUI 00:50:F2 + type 4). */
#define WPS_IE_EID             0xDDu
#define WPS_OUI_0              0x00u
#define WPS_OUI_1              0x50u
#define WPS_OUI_2              0xF2u
#define WPS_OUI_TYPE           0x04u
#define WPS_IE_HDR_LEN         4u /* OUI(3) + type(1) */
#define WPS_IE_MAX_PAYLOAD     251u /* 255 - IE id/len - 4-octet vendor header */
#define WPS_IE_MAX_LEN         (2u + WPS_IE_MAX_PAYLOAD + WPS_IE_HDR_LEN)

/* WSC attribute TLV: big-endian 16-bit type, 16-bit length, value. */
#define WPS_TLV_HDR_LEN        4u
#define WPS_TLV_MAX_VALUE      0xFFFFu
#define WPS_TLV_MAX_ATTRS      32u

/* Attribute IDs (Wi-Fi Simple Config). IDs marked "verify" in
 * docs/wps-format.md are cross-checked only against the hand-written task
 * table and still need confirmation against the WSC specification. */
#define WPS_ATTR_VERSION               0x104Au /* 1 octet (0x10 = 1.0, 0x20 = 2.0) */
#define WPS_ATTR_MSG_TYPE              0x1022u /* 1 octet message type */
#define WPS_ATTR_REQUEST_TYPE          0x103Au /* 1 octet */
#define WPS_ATTR_DEV_PASSWORD_ID       0x1012u /* 2 octets */
#define WPS_ATTR_MAC_ADDRESS           0x1020u /* 6 octets */
#define WPS_ATTR_ENROLLEE_NONCE        0x101Au /* 16 octets (confirmed, WSC) */
#define WPS_ATTR_REGISTRAR_NONCE       0x1039u /* 16 octets (confirmed, WSC) */
#define WPS_ATTR_PUBLIC_KEY            0x1032u /* opaque DH public key blob */
#define WPS_ATTR_ENCRYPTED_SETTINGS    0x100Fu /* opaque encrypted blob */
#define WPS_ATTR_CREDENTIAL            0x100Eu /* nested credential TLV */
#define WPS_ATTR_SSID                  0x1045u /* 1..32 octets */
#define WPS_ATTR_NETWORK_KEY           0x1027u /* 8..64 octets */
#define WPS_ATTR_NETWORK_KEY_INDEX     0x1026u /* 1 octet */
#define WPS_ATTR_AUTH_TYPE_FLAGS       0x1004u /* 2 octets big-endian */
#define WPS_ATTR_ENCRYPTION_TYPE_FLAGS 0x1010u /* 2 octets big-endian */
#define WPS_ATTR_CONFIG_METHODS        0x1008u /* 2 octets big-endian */
#define WPS_ATTR_MANUFACTURER          0x1021u /* text */
#define WPS_ATTR_MODEL_NAME            0x1023u /* text */
#define WPS_ATTR_MODEL_NUMBER          0x1024u /* text */
#define WPS_ATTR_PRIMARY_DEVICE_TYPE   0x1054u /* 8 octets */
#define WPS_ATTR_UUID_E                0x1047u /* 16 octets */
#define WPS_ATTR_UUID_R                0x1048u /* 16 octets */
#define WPS_ATTR_SELECTED_REGISTRAR    0x1041u /* 1 octet */
#define WPS_ATTR_AP_SETUP_LOCKED       0x1057u /* 1 octet */
#define WPS_ATTR_SERIAL_NUMBER         0x1042u /* text */
#define WPS_ATTR_WPS_STATE             0x1044u /* 1 octet */

/* On-air attributes confirmed against the WSC reference (AKN-0028,
 * ADR-0081) and used by wps_air_core.c. */
#define WPS_ATTR_ASSOC_STATE           0x1002u /* 1 octet */
#define WPS_ATTR_AUTH_TYPE             0x1003u /* 2 octets BE */
#define WPS_ATTR_AUTHENTICATOR         0x1005u /* 8 octets */
#define WPS_ATTR_CONFIG_ERROR          0x1009u /* 2 octets BE */
#define WPS_ATTR_CONN_TYPE_FLAGS       0x100Du /* 1 octet */
#define WPS_ATTR_ENCR_TYPE             0x100Fu /* 2 octets BE (inside Credential) */
#define WPS_ATTR_E_HASH1               0x1014u /* 32 octets */
#define WPS_ATTR_E_HASH2               0x1015u /* 32 octets */
#define WPS_ATTR_E_SNONCE1             0x1016u /* 16 octets */
#define WPS_ATTR_E_SNONCE2             0x1017u /* 16 octets */
#define WPS_ATTR_KEY_WRAP_AUTH         0x101Eu /* 8 octets */
#define WPS_ATTR_OS_VERSION            0x102Du /* 4 octets */
#define WPS_ATTR_RF_BANDS              0x103Cu /* 1 octet */
#define WPS_ATTR_R_HASH1               0x103Du /* 32 octets */
#define WPS_ATTR_R_HASH2               0x103Eu /* 32 octets */
#define WPS_ATTR_R_SNONCE1             0x103Fu /* 16 octets */
#define WPS_ATTR_R_SNONCE2             0x1040u /* 16 octets */

/* Fixed sizes from the WSC layout used by the helpers and validators. */
#define WPS_NONCE_LEN          16u
#define WPS_UUID_LEN           16u
#define WPS_PUBKEY_LEN         192u /* 1536-bit DH public key */
#define WPS_MAC_LEN            6u

/* Version encoding: 0x10 = WSC 1.0, 0x20 = WSC 2.0. */
#define WPS_VERSION_1_0        0x10u
#define WPS_VERSION_2_0        0x20u

/* Message Type attribute values. M1..M8 follow the WSC sequence; M2D is the
 * M2 with Encrypted Settings variant. ACK/NACK/MSG/Done values are marked
 * verify in docs/wps-format.md. */
#define WPS_MSGTYPE_M1         0x01u
#define WPS_MSGTYPE_M2         0x02u
#define WPS_MSGTYPE_M2D        0x03u
#define WPS_MSGTYPE_M3         0x04u
#define WPS_MSGTYPE_M4         0x05u
#define WPS_MSGTYPE_M5         0x06u
#define WPS_MSGTYPE_M6         0x07u
#define WPS_MSGTYPE_M7         0x08u
#define WPS_MSGTYPE_M8         0x09u
#define WPS_MSGTYPE_ACK        0x0Au /* verify */
#define WPS_MSGTYPE_NACK       0x0Bu /* verify */
#define WPS_MSGTYPE_MSG        0x0Cu /* verify */
#define WPS_MSGTYPE_DONE       0x0Du /* verify */

typedef enum {
    WPS_MSG_UNKNOWN = 0,
    WPS_MSG_M1,
    WPS_MSG_M2,
    WPS_MSG_M2D,
    WPS_MSG_M3,
    WPS_MSG_M4,
    WPS_MSG_M5,
    WPS_MSG_M6,
    WPS_MSG_M7,
    WPS_MSG_M8,
    WPS_MSG_ACK,
    WPS_MSG_NACK,
    WPS_MSG_MSG,
    WPS_MSG_DONE,
} wps_msg_kind_t;

/* One decoded TLV entry. `offset` points at the value inside the payload
 * buffer; unknown attribute IDs are kept in the list unchanged. */
typedef struct {
    uint16_t id;
    uint16_t len;
    size_t offset;
} wps_attr_t;

typedef struct {
    wps_attr_t attrs[WPS_TLV_MAX_ATTRS];
    uint8_t count;
    bool duplicate; /* at least two TLVs with the same ID */
} wps_attr_list_t;

/* Bounded attribute encoder; buf/len are views of the caller's buffer. */
typedef struct {
    uint8_t *buf;
    size_t cap;
    size_t len;
} wps_builder_t;

/* Zero the builder over out[0..cap). Returns false for NULL or zero cap. */
bool wps_builder_init(wps_builder_t *b, uint8_t *out, size_t cap);

/* Append one TLV. All-or-nothing: on AKN_ERR_NO_SPACE or AKN_ERR_INVALID_ARG
 * the builder length is unchanged. AKN_ERR_INVALID_ARG for NULL builder or
 * value pointer with nonzero length; AKN_ERR_NOT_SUPPORTED when len > 0xFFFF. */
akn_err_t wps_tlv_put(wps_builder_t *b, uint16_t id, const uint8_t *value, size_t len);

/* Convenience scalar appenders (1 octet, 2 octets big-endian). */
akn_err_t wps_tlv_put_u8(wps_builder_t *b, uint16_t id, uint8_t value);
akn_err_t wps_tlv_put_u16_be(wps_builder_t *b, uint16_t id, uint16_t value);

/*
 * Parse a WSC attribute payload into out (zeroed first). Truncated TLV header
 * or value, NULL buffer with nonzero length, or a bad output pointer fails
 * with AKN_ERR_INVALID_ARG and leaves out zeroed. More than
 * WPS_TLV_MAX_ATTRS attributes fails with AKN_ERR_NOT_SUPPORTED. Duplicate
 * IDs are kept in order and reported through out->duplicate; find() returns
 * the first occurrence.
 */
akn_err_t wps_tlv_parse(const uint8_t *buf, size_t len, wps_attr_list_t *out);

/* First entry with this ID, or NULL. */
const wps_attr_t *wps_tlv_find(const wps_attr_list_t *list, uint16_t id);

/* True when at least one entry has this ID. */
bool wps_tlv_has_id(const wps_attr_list_t *list, uint16_t id);

/* True when the parsed list contains a repeated attribute ID. */
bool wps_tlv_has_duplicate(const wps_attr_list_t *list);

/* Value view for an entry (buf + entry->offset); NULL for bad arguments. */
const uint8_t *wps_tlv_value(const uint8_t *buf, const wps_attr_t *attr);

/*
 * Safe field readers over a parsed payload:
 *  wps_get_u8      requires the attribute to exist with length exactly 1;
 *  wps_get_u16_be  requires length exactly 2 (big-endian);
 *  wps_get_bytes   requires a non-empty value no longer than max_len (max_len
 *                  == 0 means no upper bound) and returns a view into buf;
 *  wps_get_fixed   copies exactly expected_len bytes into out;
 *  wps_get_nonce   copies a 16-octet Enrollee/Registrar Nonce;
 *  wps_get_mac     copies a 6-octet MAC address;
 *  wps_get_uuid    copies a 16-octet UUID-E/UUID-R.
 * They return AKN_OK, AKN_ERR_NOT_FOUND when the ID is absent,
 * AKN_ERR_INVALID_ARG when the length does not match, and AKN_ERR_INVALID_ARG
 * for NULL pointers.
 */
akn_err_t wps_get_u8(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                     uint8_t *out);
akn_err_t wps_get_u16_be(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                         uint16_t *out);
akn_err_t wps_get_bytes(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                        size_t max_len, const uint8_t **out, size_t *out_len);
akn_err_t wps_get_fixed(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                        uint8_t *out, size_t expected_len);
akn_err_t wps_get_nonce(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                        uint8_t out[WPS_NONCE_LEN]);
akn_err_t wps_get_mac(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                      uint8_t out[WPS_MAC_LEN]);
akn_err_t wps_get_uuid(const uint8_t *buf, const wps_attr_list_t *list, uint16_t id,
                       uint8_t out[WPS_UUID_LEN]);

/*
 * Wrap a WSC attribute payload in a single vendor IE:
 *   DD <len> 00 50 F2 04 <payload...>
 * IE length is 8-bit; payload > WPS_IE_MAX_PAYLOAD fails with
 * AKN_ERR_NO_SPACE (multi-IE fragmentation is not part of AKN-0027). Returns
 * the total IE length or 0 on NULL/insufficient capacity.
 */
size_t wps_ie_build(const uint8_t *payload, size_t payload_len, uint8_t *out, size_t cap);

/*
 * Parse one WSC vendor IE. Requires out/out_len non-NULL, at least 2+4
 * octets, EID 0xDD, an IE length that fits the buffer and >= 4, OUI 00:50:F2
 * and OUI type 0x04. On AKN_OK *payload and *payload_len point into ie after the
 * 4-octet vendor header. AKN_ERR_INVALID_ARG otherwise.
 */
akn_err_t wps_ie_parse(const uint8_t *ie, size_t len, const uint8_t **payload,
                       size_t *payload_len);

/* A parsed WSC message: classification plus the raw TLV list. */
typedef struct {
    wps_msg_kind_t kind;
    uint8_t msg_type;
    uint8_t version;
    wps_attr_list_t attrs;
} wps_msg_t;

/* Static label: "M1".."M8", "M2D", "ACK", "NACK", "MSG", "Done" or "?". */
const char *wps_msg_kind_str(wps_msg_kind_t kind);

/* Human-readable attribute name, or "unknown". */
const char *wps_attr_name(uint16_t id);

/* Classification from the Message Type attribute value alone. */
wps_msg_kind_t wps_msg_kind_from_type(uint8_t msg_type);

/*
 * Parse and validate a WSC message payload (raw TLV, no vendor IE header):
 *  - TLV must be well-formed with no duplicate attribute IDs;
 *  - Version (0x104A, 1 octet) must be 0x10 or 0x20;
 *  - Message Type (0x1022, 1 octet) must classify to a known kind;
 *  - the per-message required attribute table (docs/wps-format.md) must be
 *    satisfied, with fixed sizes checked: Enrollee/Registrar Nonce 16,
 *    Public Key 192, Encrypted Settings non-empty (<= 0xFFFF).
 * Returns AKN_OK and fills out; AKN_ERR_NOT_SUPPORTED for an unknown Message
 * Type or too many attributes; AKN_ERR_INVALID_ARG for malformed TLVs,
 * duplicates, missing/incorrect required attributes or a bad version. On
 * failure out is zeroed (kind WPS_MSG_UNKNOWN).
 */
akn_err_t wps_msg_parse(const uint8_t *payload, size_t len, wps_msg_t *out);

/* True when the already-parsed message satisfies the validation table. */
bool wps_msg_valid(const uint8_t *payload, const wps_msg_t *msg);

/* Message field helpers: same semantics as wps_get_* but keyed by a parsed
 * message (its attr list and payload buffer). */
akn_err_t wps_msg_get_u8(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                         uint8_t *out);
akn_err_t wps_msg_get_u16_be(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                             uint16_t *out);
akn_err_t wps_msg_get_bytes(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                            size_t max_len, const uint8_t **out, size_t *out_len);
akn_err_t wps_msg_get_nonce(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                            uint8_t out[WPS_NONCE_LEN]);
akn_err_t wps_msg_get_mac(const uint8_t *payload, const wps_msg_t *msg, uint16_t id,
                          uint8_t out[WPS_MAC_LEN]);
akn_err_t wps_msg_get_encrypted_settings(const uint8_t *payload, const wps_msg_t *msg,
                                         const uint8_t **out, size_t *out_len);
akn_err_t wps_msg_get_public_key(const uint8_t *payload, const wps_msg_t *msg,
                                 const uint8_t **out, size_t *out_len);

/* M1 skeleton input (Enrollee -> Registrar start). Public key blob is copied
 * as raw bytes (typically a 192-octet DH key; no validation beyond bounds). */
typedef struct {
    uint8_t version;                           /* 0x10 or 0x20; 0 uses 0x10 */
    uint8_t enrollee_nonce[WPS_NONCE_LEN];
    const uint8_t *public_key;
    size_t public_key_len;                     /* 1..WPS_PUBKEY_LEN */
    uint8_t mac[WPS_MAC_LEN];
    bool include_uuid_e;
    uint8_t uuid_e[WPS_UUID_LEN];
} wps_m1_t;

/* M2 skeleton input (Registrar -> Enrollee). Optional Encrypted Settings makes
 * it the M2D variant (message type 0x03 when include_encrypted is true). */
typedef struct {
    uint8_t version;
    uint8_t enrollee_nonce[WPS_NONCE_LEN];
    uint8_t registrar_nonce[WPS_NONCE_LEN];
    const uint8_t *public_key;
    size_t public_key_len;
    const uint8_t *encrypted_settings;
    size_t encrypted_settings_len;
    bool include_encrypted;
} wps_m2_t;

/*
 * Build M1/M2 payloads (attribute TLVs, no vendor IE wrapper): Version,
 * Message Type, MAC Address (M1), Enrollee Nonce, Registrar Nonce (M2),
 * Public Key, optional UUID-E (M1), optional Encrypted Settings (M2D).
 * Returns the payload length in out[0..cap), or 0 for NULL output, invalid
 * version, zero/oversized key, oversized Encrypted Settings or insufficient
 * capacity. The builder never writes past cap.
 */
size_t wps_build_m1(const wps_m1_t *cfg, uint8_t *out, size_t cap);
size_t wps_build_m2(const wps_m2_t *cfg, uint8_t *out, size_t cap);
