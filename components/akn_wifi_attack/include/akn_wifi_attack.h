/*
 * akn_wifi_attack.h — 802.11 management-frame construction (AKN-0001): the
 * offensive counterpart to akn_wifi's receive-side dissector (dot11_frame.h).
 * Pure; host-tested against spec-derived vectors. Builds deauthentication,
 * disassociation and probe request/response frames for transmission on an
 * authorised target.
 *
 * Frame layout (IEEE 802.11 clause 9.2.4, non-HT management, 24-octet header):
 *   octet  0..1   Frame Control  (octet 0 = protocol/type/subtype bits, 0..1
 *                                 = flags; byte 0 low nibble = subtype, bits
 *                                 2-3 = type (0 = management), bits 4-7 = 0)
 *   octet  2..3   Duration
 *   octet  4..9   Address 1 (RA/DA)
 *   octet 10..15  Address 2 (TA/SA)
 *   octet 16..21  Address 3 (BSSID for the frames built here)
 *   octet 22..23  Sequence Control (0; the radio may fill it when asked)
 *   octet 24..    Body: reason/status code (2 octets, little-endian) for
 *                 deauth/disassoc/assoc, or an element list for probes.
 *
 * Layering: this is a pure L2 core. The builder takes no ESP-IDF header — it
 * builds bytes only. Transmission (esp_wifi_80211_tx) and radio-state control
 * live in the L3 port, which is target-only and not host-tested.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/* The management subtype values this builder emits (802.11 subtypes 0..15). */
typedef enum {
    DOT11_MGMT_DEAUTH = 0xCu,
    DOT11_MGMT_DISASSOC = 0xAu,
    DOT11_MGMT_BEACON = 0x8u,
    DOT11_MGMT_PROBE_REQ = 0x4u,
    DOT11_MGMT_PROBE_RESP = 0x5u,
    DOT11_MGMT_ASSOC_REQ = 0x0u,
    DOT11_MGMT_ASSOC_RESP = 0x1u
} dot11_mgmt_kind_t;

/* A broadcast address is FF in every octet. */
#define DOT11_BROADCAST 0xFFu

/* Frame header geometry (24 octets). */
#define DOT11_ADDR_LEN     6u
#define DOT11_HDR_LEN      24u
#define DOT11_OFF_FC       0u
#define DOT11_OFF_DURATION 2u
#define DOT11_OFF_ADDR1    4u  /* RA / DA */
#define DOT11_OFF_ADDR2    10u /* TA / SA */
#define DOT11_OFF_ADDR3    16u /* BSSID */
#define DOT11_OFF_SEQ      22u
#define DOT11_OFF_BODY     24u

/* Management frame Control: type 0 (management) in bits 2-3; subtype in bits 4-7. */
#define DOT11_FC_TYPE_MGMT 0x00u

/* Reason/status code word after the header (deauth, disassoc, assoc). */
#define DOT11_BODY_CODE_LEN 2u

/* Beacon fixed parameters (after the 24-octet header): timestamp 8 octets,
 * beacon interval 2 octets, capability 2 octets (little-endian). */
#define DOT11_BEACON_FIXED_LEN 12u
#define DOT11_BEACON_INTERVAL_DEFAULT 100u /* 100 TU */
#define DOT11_CAP_ESS 0x0001u

/* Information-element headers and the two elements appended to a probe. */
#define DOT11_IE_HDR_LEN    2u
#define DOT11_IE_ID_SSID    0x00u
#define DOT11_IE_ID_RATES   0x01u
#define DOT11_IE_ID_DS      0x03u
#define DOT11_RATES_LEN     4u
#define DOT11_DS_LEN        1u

/* An SSID element value is at most 32 octets. */
#define DOT11_SSID_MAX 32u

/* The element tail shared by probes and beacons: SSID (max), supported rates,
 * DS parameters (channel). */
#define DOT11_PROBE_TAIL_MAX \
    (DOT11_IE_HDR_LEN + DOT11_SSID_MAX + DOT11_IE_HDR_LEN + DOT11_RATES_LEN + DOT11_IE_HDR_LEN + DOT11_DS_LEN)

#define DOT11_PROBE_FRAME_MAX (DOT11_HDR_LEN + DOT11_PROBE_TAIL_MAX)
#define DOT11_BEACON_FRAME_MAX (DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN + DOT11_PROBE_TAIL_MAX)

/* A built frame fits in this many bytes; cap below the needed length and the build fails. */
#define DOT11_FRAME_MAX DOT11_BEACON_FRAME_MAX

/* A MAC address, six octets. */
typedef struct {
    uint8_t a[DOT11_ADDR_LEN];
} dot11_mac_t;

/*
 * Build a management frame into out[0..n-1]. dst is Address 1 (RA/DA; NULL
 * means broadcast FF..FF), src is Address 2 (TA/SA; NULL means all-zero),
 * bssid is Address 3 (NULL means broadcast FF..FF). info carries the
 * reason/status code for deauth, disassoc and association. For a probe, ssid
 * points at a NUL-terminated SSID of length 0..DOT11_SSID_MAX (NULL or "" is
 * the wildcard); the SSID, supported-rates and DS-parameter elements are
 * appended after the header. The sequence-control word is written as zero.
 *
 * Returns the frame length on success, 0 when an argument is bad, the SSID is
 * longer than 32 octets, or out is too small; AKN_ERR_NOT_SUPPORTED for an
 * unknown kind (tested as (size_t)AKN_ERR_NOT_SUPPORTED).
 */
size_t dot11_mgmt_build(dot11_mgmt_kind_t kind, const dot11_mac_t *dst,
                        const dot11_mac_t *src, const dot11_mac_t *bssid,
                        uint8_t info, const char *ssid, uint8_t *out, size_t cap);

/*
 * Build a beacon frame (IEEE 802.11 clause 9.2.4.1): 24-octet header (Address 1
 * broadcast, Address 2/3 = bssid), 12-octet fixed parameters (timestamp,
 * beacon interval, capability, little-endian) then the SSID, supported-rates
 * and DS-parameter (channel) elements. ssid/ssid_len carry raw SSID octets
 * (NULL only when ssid_len is 0; length 0 is a hidden SSID). bssid must be
 * non-NULL and channel in 1..14; beacon_interval must be non-zero. Returns
 * the frame length, or 0 for a bad argument, an SSID over 32 octets or a
 * short buffer.
 */
size_t dot11_beacon_build(const dot11_mac_t *bssid, const uint8_t *ssid, uint8_t ssid_len,
                          uint8_t channel, uint16_t beacon_interval, uint16_t capability,
                          uint64_t timestamp, uint8_t *out, size_t cap);

/*
 * Build a probe request with raw SSID octets and an explicit DS-parameter
 * channel (the per-channel flood needs the current channel in the IE).
 * Address 1 and Address 3 are broadcast, Address 2 is src (non-NULL); NULL
 * ssid with ssid_len 0 is the wildcard probe, ssid_len over 32 is refused.
 * Returns the frame length, or 0 for a bad argument or a short buffer.
 */
size_t dot11_probe_build(const dot11_mac_t *src, const uint8_t *ssid, uint8_t ssid_len,
                         uint8_t channel, uint8_t *out, size_t cap);
