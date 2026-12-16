/*
 * ble_svc.h — the pure BLE analysis step (TASKS.md STARK-1006, ADR-0027/0029):
 * fold one received advertising report into a bounded device list. The
 * host-testable heart of the service; stark_ble.c (target) only pumps the
 * NimBLE observer into it. No ESP-IDF, no I/O.
 *
 * A report is the advertiser address + its AD-structure payload (what a NimBLE
 * discovery event carries), not a raw PDU; the name is read with
 * ble_adv_find_ad. Only public advertised fields are kept (SECURITY_SCOPE §2).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "stark_err.h"

#define BLE_SVC_MAX_DEVICES 32u /* distinct advertisers tracked (bounded) */
#define BLE_SVC_NAME_MAX    29u /* a legacy-adv local name fits in 29 octets */
#define BLE_SVC_LINE        80u /* bytes a ble_svc_line() line needs incl. NUL */
#define BLE_SVC_ADDR_STR    18u /* "aa:bb:cc:dd:ee:ff" + NUL */

typedef struct {
    uint8_t addr[6];
    uint8_t addr_type; /* NimBLE own_addr_type-style: 0 public, 1 random, … */
    int8_t rssi_last;
    uint8_t name[BLE_SVC_NAME_MAX];
    uint8_t name_len; /* 0 when no local name has been seen */
} ble_device_t;

typedef struct {
    ble_device_t dev[BLE_SVC_MAX_DEVICES];
    uint16_t count;   /* distinct devices stored (<= max) */
    uint32_t reports; /* total advertising reports folded in */
} ble_svc_t;

/* Zero the device list. */
void ble_svc_init(ble_svc_t *s);

/*
 * Fold one advertising report (advertiser addr[6], addr_type, rssi, and its AD
 * payload ad[0..ad_len)) into the device list: update or add the device by
 * address, refresh its RSSI, and record its local name when present (via
 * ble_adv_find_ad). STARK_OK when counted; STARK_ERR_INVALID_ARG for a NULL
 * argument. The table is bounded — once full, a new address is ignored, not
 * overflowed. s and addr must be non-NULL (ad may be NULL only when ad_len is 0).
 */
stark_err_t ble_svc_on_report(ble_svc_t *s, const uint8_t addr[6], uint8_t addr_type, int8_t rssi,
                              const uint8_t *ad, size_t ad_len);

/*
 * The BLE half of the survey file (TASKS.md STARK-1008, docs/wifi-format.md): the
 * line at *cursor (start at 0) into out[0..n), newline included, *len its length,
 * *cursor advanced. First `ble devices=<n> reports=<n>`, then one
 * `dev=<addr> type=<t> rssi=<dbm> name=<name>` per device in table order, where
 * addr is ble_svc_addr_str() and name the advertised local name with every byte
 * outside '!'..'~' shown as '.' ("-" when none was seen). Public advertised fields
 * only (SECURITY_SCOPE §2). STARK_OK with *len == 0 after the last line;
 * STARK_ERR_INVALID_ARG, writing nothing, for a NULL argument or n < BLE_SVC_LINE.
 */
stark_err_t ble_svc_line(const ble_svc_t *s, uint32_t *cursor, char *out, size_t n, size_t *len);

/* An address as text, most significant octet first (NimBLE stores addr[0] as the
 * least significant): "55:44:33:22:11:00" for {0x00,0x11,…,0x55}. out must hold
 * BLE_SVC_ADDR_STR bytes; does nothing for a NULL argument or a shorter buffer. */
void ble_svc_addr_str(const uint8_t addr[6], char *out, size_t n);

/* The device's local name as printable text into out (n >= BLE_SVC_NAME_MAX + 1):
 * bytes outside '!'..'~' become '.', "-" when no name was seen. Does nothing for a
 * NULL argument or a shorter buffer. */
void ble_svc_name_str(const ble_device_t *d, char *out, size_t n);
