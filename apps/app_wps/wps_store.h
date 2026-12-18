/*
 * wps_store.h — authorised WPS test-record writer for the WiFi: WPS PIN app
 * (TASKS.md AKN-0034, ADR-0082). Writes captures/wps_result_NNNN.txt through
 * the storage API with atomic write, byte-exact read-back validation and the
 * next free NNNN index (0001..9999). The record contains the recovered PIN,
 * SSID and PSK in plain text and is written only after an explicit operator
 * confirmation; logs never contain PIN/PSK/SSID/BSSID.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"

#define WPS_STORE_NAME_MAX 32u
#define WPS_STORE_PATH_MAX 64u

typedef struct {
    char pin[9];
    char ssid[33];
    char psk[65];
    uint8_t bssid[6];
    uint8_t channel;
    uint16_t auth_type;
    uint16_t encr_type;
    uint32_t attempted;
    bool single_mode;
} wps_store_result_t;

/* True when a captures/ file name is wps_result_NNNN.txt (NNNN 0001..9999). */
bool wps_store_parse_name(const char *name, uint32_t *index);

/*
 * Find the next free wps_result_NNNN.txt in captures/, write the authorised
 * test record atomically and read it back byte-for-byte. Returns AKN_OK and
 * fills path_out ("captures/wps_result_NNNN.txt") and *saved_index. Errors:
 * AKN_ERR_INVALID_ARG for NULL/empty fields, AKN_ERR_BUSY while exported,
 * AKN_ERR_STATE when not mounted, AKN_ERR_NO_SPACE past 9999, or the storage
 * error.
 */
akn_err_t wps_store_save(const wps_store_result_t *result, char *path_out, size_t path_cap,
                         uint32_t *saved_index);
