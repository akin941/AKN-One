/*
 * akn_ble_attack.h — BLE advertising payload construction and the pure
 * radio/policy core (TASKS.md AKN-0010, ADR-0053): the transmit-side
 * counterpart to akn_ble's receive-side ble_adv dissector.
 *
 * Two pure pieces, both host-tested and free of ESP-IDF headers:
 *   1. AD-structure builders that append Bluetooth LE legacy advertising
 *      data (Flags 0x01, 16/128-bit Service UUID lists 0x02/0x03 and
 *      0x06/0x07, Local Name 0x08/0x09, Manufacturer Data 0xFF, Service Data
 *      0x16) plus complete iBeacon and Eddystone-URL/UID frames. A legacy
 *      advertising payload is at most 31 octets (AKN_BLE_ADV_MAX); every
 *      builder refuses to overflow that bound or the caller's buffer.
 *   2. The policy/arbiter core: hard interval/duration/rate limits a caller
 *      cannot exceed, and the single-radio state machine that refuses
 *      advertising while the passive scan owns the radio and vice versa.
 *
 * The NimBLE radio port lives in port/ble_attack_port.c and is declared by
 * akn_ble_attack_port.h. Nothing here starts at boot (ADR-0053 §3).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/* Legacy advertising payload maximum (Bluetooth Core Spec Vol 3 Part C 11). */
#define AKN_BLE_ADV_MAX 31u

/* AD structure type codes this builder emits (Bluetooth Assigned Numbers). */
#define BLE_AD_TYPE_FLAGS         0x01u
#define BLE_AD_TYPE_UUID16_PARTIAL 0x02u
#define BLE_AD_TYPE_UUID16_FULL    0x03u
#define BLE_AD_TYPE_UUID128_PARTIAL 0x06u
#define BLE_AD_TYPE_UUID128_FULL    0x07u
#define BLE_AD_TYPE_NAME_SHORT     0x08u
#define BLE_AD_TYPE_NAME_FULL      0x09u
#define BLE_AD_TYPE_SVC_DATA16     0x16u
#define BLE_AD_TYPE_MFG_SPECIFIC   0xFFu

/* Common Flags octet bits (Bluetooth Core Spec Vol 3 Part C 18.1). */
#define BLE_AD_FLAG_LE_LIMITED_DISC 0x01u
#define BLE_AD_FLAG_LE_GENERAL_DISC 0x02u
#define BLE_AD_FLAG_NO_BREDR        0x04u
/* LE General Discoverable, BR/EDR not supported — the usual beacon flag. */
#define BLE_AD_FLAG_DEFAULT (BLE_AD_FLAG_LE_GENERAL_DISC | BLE_AD_FLAG_NO_BREDR)

/* Apple iBeacon constants (manufacturer 0x004C, type 0x02, length 0x15). */
#define BLE_IBEACON_COMPANY_ID 0x004Cu
#define BLE_IBEACON_TYPE       0x02u
#define BLE_IBEACON_LEN        0x15u

/* Eddystone service UUID 0xFEAA and frame types (Google Eddystone spec). */
#define BLE_EDDYSTONE_UUID        0xFEAAu
#define BLE_EDDYSTONE_FRAME_UID   0x00u
#define BLE_EDDYSTONE_FRAME_URL   0x10u
#define BLE_EDDYSTONE_UID_NS_LEN  10u
#define BLE_EDDYSTONE_UID_INST_LEN 6u

/*
 * Append one complete AD structure to buf starting at off and return the new
 * total length, or 0 when an argument is bad or the result would exceed
 * cap or AKN_BLE_ADV_MAX. The caller keeps composing by passing the returned
 * length as the next off. All appenders follow the same contract.
 */

/* Flags structure: [len=2][0x01][flags]. */
size_t ble_adv_ad_flags(uint8_t *buf, size_t off, size_t cap, uint8_t flags);

/*
 * 16-bit Service UUID list: [len=1+2*count][0x03 complete | 0x02 partial]
 * followed by each UUID little-endian on air (lo, hi).
 */
size_t ble_adv_ad_uuid16(uint8_t *buf, size_t off, size_t cap, const uint16_t *uuids, size_t count,
                         bool complete);

/*
 * 128-bit Service UUID list: [len=1+16*count][0x07 complete | 0x06 partial]
 * followed by each UUID's 16 octets in BLE on-air order (caller supplies the
 * bytes least-significant-octet first; uuids holds count*16 octets).
 */
size_t ble_adv_ad_uuid128(uint8_t *buf, size_t off, size_t cap, const uint8_t *uuids, size_t count,
                          bool complete);

/*
 * Local Name: [len=1+name_len][0x09 complete | 0x08 shortened][name bytes].
 * name must be non-NULL when len > 0; len may be 0 (emits just the type).
 */
size_t ble_adv_ad_name(uint8_t *buf, size_t off, size_t cap, const char *name, size_t len,
                       bool complete);

/*
 * Manufacturer Specific Data: [len=3+data_len][0xFF][company lo][company hi]
 * [data bytes]. company_id is written little-endian on air.
 */
size_t ble_adv_ad_mfg(uint8_t *buf, size_t off, size_t cap, uint16_t company_id,
                      const uint8_t *data, size_t data_len);

/*
 * 16-bit Service Data: [len=3+data_len][0x16][uuid lo][uuid hi][data bytes].
 */
size_t ble_adv_ad_service_data16(uint8_t *buf, size_t off, size_t cap, uint16_t uuid,
                                 const uint8_t *data, size_t data_len);

/*
 * iBeacon structure as Manufacturer Specific Data:
 *   [len=0x1A][0xFF][4C 00][02 15][16-byte UUID][major BE][minor BE][tx power]
 * uuid is 16 octets in canonical order (as printed in the UUID string, most
 * significant first). tx_power is the calibrated RSSI at 1 m (signed).
 * Emits AD structure only (27 octets); use ble_adv_build_ibeacon for the
 * complete payload including Flags.
 */
size_t ble_adv_ad_ibeacon(uint8_t *buf, size_t off, size_t cap, const uint8_t uuid[16],
                          uint16_t major, uint16_t minor, int8_t tx_power);

/*
 * Eddystone-URL frame as Service Data (UUID 0xFEAA):
 *   [len][0x16][AA FE][0x10][tx power][encoded URL]
 * url is a NUL-terminated http:// or https:// URL; the scheme is folded into
 * the Eddystone scheme byte and the common domain suffixes into the reserved
 * expansion bytes (e.g. ".com/" -> 0x06). Characters outside the Eddystone
 * URL alphabet make the call fail (returns 0).
 */
size_t ble_adv_ad_eddystone_url(uint8_t *buf, size_t off, size_t cap, int8_t tx_power,
                                const char *url);

/*
 * Eddystone-UID frame as Service Data (UUID 0xFEAA):
 *   [len=0x17][0x16][AA FE][0x00][tx power][10-byte namespace][6-byte instance][00 00 RFU]
 */
size_t ble_adv_ad_eddystone_uid(uint8_t *buf, size_t off, size_t cap, int8_t tx_power,
                                const uint8_t ns[BLE_EDDYSTONE_UID_NS_LEN],
                                const uint8_t instance[BLE_EDDYSTONE_UID_INST_LEN]);

/*
 * Complete legacy payloads: Flags (0x06) followed by the format's AD structure.
 * Return the total payload length (octets) or 0 on error/overflow.
 */
size_t ble_adv_build_ibeacon(uint8_t *out, size_t cap, const uint8_t uuid[16], uint16_t major,
                             uint16_t minor, int8_t tx_power);
size_t ble_adv_build_eddystone_url(uint8_t *out, size_t cap, int8_t tx_power, const char *url);
size_t ble_adv_build_eddystone_uid(uint8_t *out, size_t cap, int8_t tx_power,
                                   const uint8_t ns[BLE_EDDYSTONE_UID_NS_LEN],
                                   const uint8_t instance[BLE_EDDYSTONE_UID_INST_LEN]);

/* -------------------------------------------------------------------------
 * Policy limits and single-radio arbiter (AKN-0010 AC 3 and AC 4).
 *
 * Hard limits fixed here (a Kconfig knob is deliberately not exposed: the
 * policy is a safety bound, not a tunable). The policy clamps an out-of-range
 * request INTO these bounds; a zero field is an invalid request, not a
 * default. Callers therefore cannot ask for a faster interval, a longer run,
 * a larger burst or more starts per window than these constants allow.
 * ------------------------------------------------------------------------- */

#define AKN_BLE_ADV_MIN_INTERVAL_MS 100u   /* non-connectable minimum, 160 units */
#define AKN_BLE_ADV_MAX_INTERVAL_MS 10240u /* 16,384 units */
#define AKN_BLE_ADV_MAX_DURATION_MS 60000u /* one run ends at 60 s at the latest */
#define AKN_BLE_ADV_MAX_BURST       32u    /* payload rotations per run */
#define AKN_BLE_ADV_MAX_STARTS      8u     /* run starts per rate window */
#define AKN_BLE_ADV_START_WINDOW_MS 60000u
#define AKN_BLE_ADV_MIN_RESTART_GAP_MS 1000u /* cool-down between runs */

/* Advertising interval units: 0.625 ms per unit (Core Spec Vol 6 Part B 4.4.1). */
#define AKN_BLE_ADV_ITVL_UNITS_MIN 160u
#define AKN_BLE_ADV_ITVL_UNITS_MAX 16384u

typedef struct {
    uint16_t interval_ms; /* requested advertising interval, ms */
    uint32_t duration_ms; /* requested run duration, ms */
    uint8_t burst;        /* payload rotations requested (1..max) */
} ble_adv_request_t;

typedef struct {
    uint16_t interval_ms; /* clamped interval, ms */
    uint16_t itvl_units;  /* clamped interval in 0.625 ms units, rounded up */
    uint32_t duration_ms; /* clamped duration, ms */
    uint8_t burst;        /* clamped burst count */
} ble_adv_effective_t;

/*
 * Clamp req into the fixed limits and produce the effective parameters the
 * radio port accepts. AKN_ERR_INVALID_ARG when a pointer is NULL or any
 * request field is zero.
 */
akn_err_t ble_adv_policy_apply(const ble_adv_request_t *req, ble_adv_effective_t *out);

typedef enum {
    BLE_RADIO_IDLE = 0, /* nobody owns the radio */
    BLE_RADIO_SCAN,     /* passive scan owns the radio */
    BLE_RADIO_ADV,      /* our non-connectable advertising owns the radio */
    BLE_RADIO_CONNECT,  /* a GATT connection owns the radio (AKN-0012) */
} ble_radio_mode_t;

typedef struct {
    ble_radio_mode_t mode;
    uint32_t adv_start_ms;
    uint32_t adv_duration_ms;
    uint8_t adv_burst_used;
    uint8_t adv_burst_max;
    bool adv_started_once;
    uint32_t adv_last_stop_ms;
    bool rate_window_valid;
    uint32_t rate_window_start_ms;
    uint8_t rate_starts;
} ble_radio_arbiter_t;

/* Reset the arbiter to IDLE with no rate history. */
void ble_radio_arbiter_init(ble_radio_arbiter_t *a);

/*
 * Take the radio for the passive scan. Refused with AKN_ERR_BUSY while
 * advertising owns it; idempotent while scanning.
 */
akn_err_t ble_radio_scan_begin(ble_radio_arbiter_t *a);

/* Release the scan's ownership. Ignored while advertising owns the radio. */
void ble_radio_scan_end(ble_radio_arbiter_t *a);

/*
 * Take the radio for a GATT connection/discovery (AKN-0012, ADR-0062):
 * refused with AKN_ERR_BUSY while scanning, advertising or already connected.
 * The passive scan is stopped and released before a connection begins.
 */
akn_err_t ble_radio_connect_begin(ble_radio_arbiter_t *a);

/* Release the connection's ownership (ignored when not connected). */
void ble_radio_connect_end(ble_radio_arbiter_t *a);

/*
 * Start an advertising run. Refused with AKN_ERR_BUSY while scanning or
 * advertising, during the restart cool-down, or when the rate window's start
 * budget is exhausted. Applies the policy limits itself and writes the
 * clamped parameters to out_eff (required unless NULL-arg error). The first
 * payload configuration counts as burst 1.
 */
akn_err_t ble_radio_adv_begin(ble_radio_arbiter_t *a, const ble_adv_request_t *req,
                              uint32_t now_ms, ble_adv_effective_t *out_eff);

/*
 * End an advertising run. AKN_ERR_STATE when no run is active; a successful
 * stop starts the restart cool-down.
 */
akn_err_t ble_radio_adv_stop(ble_radio_arbiter_t *a, uint32_t now_ms);

/*
 * True once the active run has reached its clamped duration; the caller must
 * stop it (the policy core never exceeds the requested bound). Always false
 * when not advertising.
 */
bool ble_radio_adv_expired(const ble_radio_arbiter_t *a, uint32_t now_ms);

/*
 * Rotate to another payload configuration inside the active run. Refused
 * with AKN_ERR_STATE when not advertising and AKN_ERR_BUSY once the run's
 * clamped burst budget is used up.
 */
akn_err_t ble_radio_adv_renew_payload(ble_radio_arbiter_t *a);

/* Current radio owner. */
ble_radio_mode_t ble_radio_mode(const ble_radio_arbiter_t *a);
