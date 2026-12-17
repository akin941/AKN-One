/*
 * eapol_core.h — pure EAPOL-Key / PMKID dissection and handshake pairing
 * (TASKS.md AKN-0009, ADR-0060). No ESP-IDF header, no I/O, no allocation:
 * the receive path hands a complete 802.11 data frame (raw capture bytes) and
 * this core extracts the LLC/SNAP-wrapped EAPOL-Key message, its M1..M4 role,
 * replay counter, nonce, MIC and any PMKID key-data KDE. Views point into the
 * caller's frame buffer; nothing is copied except when pairing.
 *
 * Frames that are not EAPOL-Key payloads — management frames such as WPA3/SAE
 * authentication, protected/encrypted data frames, non-EAPOL LLC payloads and
 * non-RSN EAPOL descriptor types — are reported as AKN_ERR_NOT_FOUND (skipped).
 * A frame whose EAPOL-Key header or declared length is cut short is
 * AKN_ERR_INVALID_ARG; a valid EAPOL frame larger than EAPOL_MAX_LEN is
 * AKN_ERR_NOT_SUPPORTED.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "survey.h"

#define EAPOL_LLC_SNAP_LEN    8u
#define EAPOL_HDR_LEN         4u  /* version, type, 2-octet length */
#define EAPOL_KEY_BODY_MIN    95u /* fixed EAPOL-Key fields before Key Data */
#define EAPOL_NONCE_LEN       32u
#define EAPOL_MIC_LEN         16u
#define EAPOL_PMKID_LEN       16u
/* Full EAPOL frame (4-octet header + key body) kept for pairing and export. */
#define EAPOL_MAX_LEN         512u
#define EAPOL_KEY_DATA_MAX    (EAPOL_MAX_LEN - EAPOL_HDR_LEN - EAPOL_KEY_BODY_MIN)

/* Key Information bits (network byte order 16-bit word). */
#define EAPOL_KEYINFO_INSTALL 0x0040u
#define EAPOL_KEYINFO_ACK     0x0080u
#define EAPOL_KEYINFO_MIC     0x0100u
#define EAPOL_KEYINFO_SECURE  0x0200u
#define EAPOL_KEYINFO_ERROR   0x0400u
#define EAPOL_KEYINFO_REQUEST 0x0800u

/* PMKID key-data KDE: vendor tag 0xDD, length 0x14, OUI 00:0F:AC, type 0x04. */
#define EAPOL_PMKID_KDE_TAG   0xDDu
#define EAPOL_PMKID_KDE_LEN   0x14u
#define EAPOL_PMKID_KDE_TYPE  0x04u

/* The four EAPOL-Key messages of the RSN 4-way handshake. */
typedef enum {
    EAPOL_MSG_UNKNOWN = 0,
    EAPOL_MSG_M1,
    EAPOL_MSG_M2,
    EAPOL_MSG_M3,
    EAPOL_MSG_M4,
} eapol_msg_t;

/* A dissected EAPOL-Key frame. Nonce/MIC/PMKID are copied values; eapol and
 * key_data are views into the caller's frame buffer. */
typedef struct {
    eapol_msg_t msg;
    uint8_t descriptor_type;
    uint16_t key_info;
    uint16_t key_length;
    uint64_t replay_counter;
    uint8_t nonce[EAPOL_NONCE_LEN]; /* ANonce in M1/M3, SNonce in M2/M4 */
    uint8_t mic[EAPOL_MIC_LEN];     /* zero when the MIC bit is clear */
    bool has_mic;
    uint8_t ap[6];
    uint8_t sta[6];
    bool has_pmkid;
    uint8_t pmkid[EAPOL_PMKID_LEN];
    const uint8_t *eapol; /* EAPOL header start (view), includes 4-octet header */
    size_t eapol_len;
    const uint8_t *key_data;
    size_t key_data_len;
} eapol_key_t;

/*
 * Parse a complete 802.11 data frame into out. Data frames with ToDS xor
 * FromDS, an unprotected payload, LLC/SNAP AA AA 03 00 00 00 88 8E, EAPOL
 * type 2 (EAPOL-Key) and RSN descriptor type 2 are accepted; the AP and STA
 * MACs follow the DS bits. A malformed EAPOL-Key field, a Key Data length
 * past the EAPOL body, or a declared EAPOL length past the captured frame
 * returns AKN_ERR_INVALID_ARG; a non-EAPOL frame or skipped frame returns
 * AKN_ERR_NOT_FOUND; frames over EAPOL_MAX_LEN return AKN_ERR_NOT_SUPPORTED.
 * Returns AKN_OK for a well-formed EAPOL-Key (msg may be UNKNOWN).
 */
akn_err_t eapol_parse_frame(const uint8_t *frame, size_t len, eapol_key_t *out);

/* Static label: "M1", "M2", "M3", "M4" or "?". */
const char *eapol_msg_str(eapol_msg_t msg);

/*
 * Copy the SSID for a BSSID out of a survey snapshot (survey_find_ap): true
 * when the AP is tracked, has a non-hidden SSID of 1..32 octets and fits *out.
 * ssid/ssid_len must be non-NULL.
 */
bool eapol_survey_ssid(const wifi_survey_t *survey, const uint8_t bssid[6], uint8_t *ssid,
                       uint8_t *ssid_len);

/* One stored handshake message used for hashcat pairing. */
typedef struct {
    bool have;
    uint8_t nonce[EAPOL_NONCE_LEN];
    uint8_t mic[EAPOL_MIC_LEN];
    uint8_t eapol[EAPOL_MAX_LEN];
    uint16_t eapol_len;
} eapol_slot_t;

typedef struct {
    bool has_peer;
    uint8_t ap[6];
    uint8_t sta[6];
    eapol_slot_t m[4]; /* index 0 = M1 .. 3 = M4 */
} eapol_handshake_t;

/* Selected usable pair for a hashcat 22000 EAPOL line. message_pair uses the
 * hashcat values: 0=M1+M2 (00), 1=M1+M4 (01), 2=M2+M3 (02), 3=M3+M4 (03). */
typedef struct {
    uint8_t message_pair;
    uint8_t ap[6];
    uint8_t sta[6];
    uint8_t anonce[EAPOL_NONCE_LEN];
    uint8_t mic[EAPOL_MIC_LEN];
    uint8_t eapol[EAPOL_MAX_LEN];
    uint16_t eapol_len;
} eapol_pair_t;

/* Clear the handshake pairing state. */
void eapol_handshake_init(eapol_handshake_t *h);

/*
 * Store one parsed message (M1..M4). A change of AP/STA resets the pairing
 * state first, so messages from a different client never pair. Returns true
 * when the message was stored.
 */
bool eapol_handshake_add(eapol_handshake_t *h, const eapol_key_t *k);

/* True when at least one of the pairs M1+M2, M1+M4, M2+M3, M3+M4 is held. */
bool eapol_handshake_ready(const eapol_handshake_t *h);

/*
 * Export the best usable pair (priority 00, 01, 02, 03) into out. For every
 * pair ANonce comes from the AP message (M1/M3), while MIC and EAPOL come
 * from the supplicant/authenticator frame hashcat expects (M2/M4). Returns
 * false and leaves out untouched when no pair is ready or arguments are NULL.
 */
bool eapol_handshake_export(const eapol_handshake_t *h, eapol_pair_t *out);
