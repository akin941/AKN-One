/*
 * stark_wifi_attack.h — 802.11 management-frame construction (AKN-0001): the
 * offensive counterpart to stark_wifi's receive-side dissector (dot11_frame.h).
 * Pure; host-tested against spec-derived vectors. Builds deauth, disassociation
 * and probe request/response frames for transmission on an authorized target.
 *
 * Layering: this is a L2 pure core + L3 port component. The builder here takes
 * no ESP-IDF header — it builds bytes only. Transmission (esp_wifi_80211_tx)
 * and radio-state control live in the port, which is target-only and not
 * host-tested. No field carries another network's key/EAPOL/payload: a built
 * frame is handed to the caller for one shot on the radio interface.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "stark_err.h"

/* The management subtype values this builder emits (802.11, subtypes 0..15). */
typedef enum {
    DOT11_MGMT_DEAUTH = 0xCu,
    DOT11_MGMT_DISASSOC = 0xAu,
    DOT11_MGMT_PROBE_REQ = 0x4u,
    DOT11_MGMT_PROBE_RESP = 0x5u,
    DOT11_MGMT_ASSOC_REQ = 0x0u,
    DOT11_MGMT_ASSOC_RESP = 0x1u
} dot11_mgmt_kind_t;

/* A broadcast address is FF in every octet. */
#define DOT11_BROADCAST 0xFFu

/* Address field widths and the fixed header. Three address fields, then a two
 * octet duration field and a two octet frame-control field. */
#define DOT11_ADDR_LEN   6u
#define DOT11_HDR_FIELDS 3u /* dst + src + addr3/bssid */
#define DOT11_HDR_BYTES   (DOT11_ADDR_LEN * DOT11_HDR_FIELDS)
#define DOT11_FIXED       (DOT11_HDR_BYTES + 4u) /* + duration(2) + FC(2) */

/* A MAC address, six octets. */
typedef struct {
    uint8_t a[DOT11_ADDR_LEN];
} dot11_mac_t;

/* An SSID element value is at most 32 octets. */
#define DOT11_SSID_MAX    32u

/* A built frame fits in this many bytes; cap below it and the build fails. */
#define DOT11_FRAME_MAX   (DOT11_FIXED + DOT11_SSID_MAX)

/*
 * Build a management frame into out[0..n-1]. dst is addr1, src is addr2, bssid
 * is addr3 for deauth/disassoc/association; pass NULL for bssid to emit the
 * broadcast address (probe request DA). info carries the reason/status code
 * for deauth, disassoc and association. For a probe, ssid points at a
 * NUL-terminated SSID of length 0..DOT11_SSID_MAX; pass NULL for an empty
 * wildcard SSID. Returns the frame length on success, 0 with STARK_ERR_INVALID_ARG
 * when an argument is bad or out is too small, STARK_ERR_NOT_SUPPORTED for an
 * unknown kind.
 */
size_t dot11_mgmt_build(dot11_mgmt_kind_t kind, const dot11_mac_t *dst,
                        const dot11_mac_t *src, const dot11_mac_t *bssid,
                        uint8_t info, const char *ssid, uint8_t *out, size_t cap);
