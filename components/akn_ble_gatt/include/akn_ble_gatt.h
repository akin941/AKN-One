/*
 * akn_ble_gatt.h — pure BLE GATT explorer core (TASKS.md AKN-0012, ADR-0062):
 * host-testable UUID formatting, the bounded service/characteristic model,
 * property bit-mask decoding, list/value formatting and the connection state
 * machine. No ESP-IDF header, no radio call, no clock (callers pass ms).
 *
 * UUIDs are stored in canonical (printed) order, most significant octet
 * first, with len 2 (16-bit), 4 (32-bit) or 16 (128-bit). The NimBLE port
 * converts its little-endian 128-bit values with akn_gatt_uuid_from_le128().
 *
 * The connection state machine is IDLE -> CONNECTING -> DISCOVERING -> READY
 * -> DISCONNECTED, with a connect timeout and a discovery timeout, user
 * cancel and remote/error disconnect. The port and app never write the
 * states directly.
 *
 * The NimBLE client port lives in port/ble_gatt_port.c and is declared by
 * akn_ble_gatt_port.h. Read is the only GATT operation exposed; there is no
 * write/notify path (no hidden writes).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define AKN_GATT_MAX_SERVICES 12u /* bounded discovered service table */
#define AKN_GATT_MAX_CHARS    32u /* bounded discovered characteristic table */
#define AKN_GATT_UUID_LEN     16u /* 128-bit UUID bytes */
#define AKN_GATT_UUID_STR     37u /* canonical 128-bit UUID + NUL */
#define AKN_GATT_PROPS_STR    72u /* every property token + separators + NUL */
#define AKN_GATT_LINE_MAX     72u /* longest service/characteristic line + NUL */
#define AKN_GATT_VALUE_MAX    16u /* read value bytes kept */
#define AKN_GATT_VALUE_STR    (AKN_GATT_VALUE_MAX * 2u + 1u) /* hex + NUL */

/* Connect and discovery deadlines enforced by akn_gatt_ctrl_tick(). */
#define AKN_GATT_CONNECT_TIMEOUT_MS   10000u
#define AKN_GATT_DISCOVERY_TIMEOUT_MS 10000u

/* Characteristic property bits (Bluetooth Core Spec Vol 3 Part G 3.3.1.1). */
#define AKN_GATT_PROP_BROADCAST    0x01u
#define AKN_GATT_PROP_READ         0x02u
#define AKN_GATT_PROP_WRITE_NO_RSP 0x04u
#define AKN_GATT_PROP_WRITE        0x08u
#define AKN_GATT_PROP_NOTIFY       0x10u
#define AKN_GATT_PROP_INDICATE     0x20u
#define AKN_GATT_PROP_SIGNED_WRITE 0x40u
#define AKN_GATT_PROP_EXTENDED     0x80u

/* A 16/32/128-bit UUID in canonical (printed) byte order. */
typedef struct {
    uint8_t len;  /* 2, 4 or 16 */
    uint8_t bytes[AKN_GATT_UUID_LEN]; /* most significant octet first */
} akn_gatt_uuid_t;

typedef struct {
    akn_gatt_uuid_t uuid;
    uint16_t def_handle; /* characteristic declaration handle */
    uint16_t val_handle; /* characteristic value handle (read target) */
    uint8_t properties;  /* AKN_GATT_PROP_* bit mask */
} akn_gatt_chr_t;

typedef struct {
    akn_gatt_uuid_t uuid;
    uint16_t start_handle;
    uint16_t end_handle;
    uint16_t chr_first; /* first index in the model's flat char array */
    uint16_t chr_count;
} akn_gatt_service_t;

typedef struct {
    akn_gatt_service_t svc[AKN_GATT_MAX_SERVICES];
    uint16_t svc_count;
    akn_gatt_chr_t chr[AKN_GATT_MAX_CHARS];
    uint16_t chr_count;
} akn_gatt_model_t;

/* ---- UUIDs ------------------------------------------------------------------------------- */

/* Build a 16-bit UUID (len 2) from its value. NULL is ignored. */
void akn_gatt_uuid_from_u16(akn_gatt_uuid_t *u, uint16_t value);

/* Build a 32-bit UUID (len 4) from its value. NULL is ignored. */
void akn_gatt_uuid_from_u32(akn_gatt_uuid_t *u, uint32_t value);

/*
 * Build a 128-bit UUID from 16 little-endian bytes (NimBLE's u128.value[16],
 * least significant octet first), reversing them into canonical order.
 * NULL is ignored.
 */
void akn_gatt_uuid_from_le128(akn_gatt_uuid_t *u, const uint8_t le[16]);

/* True when both UUIDs have the same length and bytes. */
bool akn_gatt_uuid_eq(const akn_gatt_uuid_t *a, const akn_gatt_uuid_t *b);

/*
 * Format a UUID as text: 16-bit "0x%04x", 32-bit "0x%08x" (lowercase), 128-bit
 * full canonical "xxxxxxxx-xxxx-xxxx-xxxx-xxxxxxxxxxxx" (lowercase). Writes
 * into out[0..n); n must hold AKN_GATT_UUID_STR bytes. AKN_ERR_INVALID_ARG,
 * writing nothing, for a NULL argument, an unknown length or a short buffer.
 */
akn_err_t akn_gatt_uuid_str(const akn_gatt_uuid_t *u, char *out, size_t n);

/* ---- Properties -------------------------------------------------------------------------- */

/*
 * Decode a property bit mask into human-readable tokens separated by single
 * spaces, in bit order: BROADCAST READ WRITE_NO_RSP WRITE NOTIFY INDICATE
 * SIGNED_WRITE EXTENDED; "-" when the mask is zero. out must hold
 * AKN_GATT_PROPS_STR bytes (n >= token length + 1). AKN_ERR_INVALID_ARG,
 * writing nothing, for a NULL argument or a short buffer.
 */
akn_err_t akn_gatt_props_str(uint8_t props, char *out, size_t n);

/* True when the READ property bit is set. */
bool akn_gatt_props_has_read(uint8_t props);

/* ---- Service/characteristic model -------------------------------------------------------- */

/* Zero the model. NULL is ignored. */
void akn_gatt_model_init(akn_gatt_model_t *m);

/*
 * Append a service. AKN_ERR_INVALID_ARG for a NULL pointer, an invalid UUID
 * length, or handles with start < 1 or end < start; AKN_ERR_NO_MEM when the
 * service table is full.
 */
akn_err_t akn_gatt_model_add_service(akn_gatt_model_t *m, const akn_gatt_uuid_t *uuid,
                                     uint16_t start_handle, uint16_t end_handle);

/*
 * Append a characteristic to the most recently added service. AKN_ERR_INVALID_ARG
 * for a NULL pointer, bad UUID length, zero handles or a service index that is
 * not the last service; AKN_ERR_NO_MEM when the characteristic table is full.
 */
akn_err_t akn_gatt_model_add_char(akn_gatt_model_t *m, uint16_t service_index,
                                  const akn_gatt_uuid_t *uuid, uint16_t def_handle,
                                  uint16_t val_handle, uint8_t properties);

/* Service/characteristic by index, or NULL when out of range or m is NULL. */
const akn_gatt_service_t *akn_gatt_model_service(const akn_gatt_model_t *m, uint16_t index);
const akn_gatt_chr_t *akn_gatt_model_chr(const akn_gatt_model_t *m, uint16_t index);

/* ---- List and value formatting ----------------------------------------------------------- */

/*
 * One list line into out (n >= line length + 1, up to AKN_GATT_LINE_MAX):
 *   service: "S<index> <uuid> h=<start>-<end> n=<chrs>"
 *   char:    "<uuid> h=<val_handle> <properties>"
 * lowercase identifiers, 4-digit hexadecimal handles. Returns AKN_ERR_INVALID_ARG,
 * writing nothing, for a NULL argument or a short buffer.
 */
akn_err_t akn_gatt_service_line(const akn_gatt_service_t *svc, uint16_t index, char *out,
                                size_t n);
akn_err_t akn_gatt_char_line(const akn_gatt_chr_t *chr, char *out, size_t n);

/*
 * Format up to AKN_GATT_VALUE_MAX value bytes as contiguous lowercase hex
 * ("0102ab"), or "-" when len is zero. out must hold AKN_GATT_VALUE_STR bytes
 * (or 2 for the empty indicator). AKN_ERR_INVALID_ARG, writing nothing, for a
 * NULL buffer, NULL data with len > 0, len > AKN_GATT_VALUE_MAX or a short out.
 */
akn_err_t akn_gatt_format_value(const uint8_t *data, size_t len, char *out, size_t n);

/* ---- Connection state machine ------------------------------------------------------------ */

typedef enum {
    AKN_GATT_STATE_IDLE = 0,
    AKN_GATT_STATE_CONNECTING,
    AKN_GATT_STATE_DISCOVERING,
    AKN_GATT_STATE_READY,
    AKN_GATT_STATE_DISCONNECTED,
} akn_gatt_state_t;

typedef enum {
    AKN_GATT_DISC_NONE = 0,
    AKN_GATT_DISC_USER,
    AKN_GATT_DISC_TIMEOUT,
    AKN_GATT_DISC_REMOTE,
    AKN_GATT_DISC_ERROR,
} akn_gatt_disconnect_reason_t;

typedef struct {
    akn_gatt_state_t state;
    akn_gatt_disconnect_reason_t reason;
    uint32_t started_ms;
    uint32_t deadline_ms;
} akn_gatt_ctrl_t;

/* Zero the controller into IDLE with reason NONE. NULL is ignored. */
void akn_gatt_ctrl_init(akn_gatt_ctrl_t *c);

/*
 * IDLE/DISCONNECTED -> CONNECTING at now_ms, with the connect timeout deadline.
 * AKN_ERR_INVALID_ARG for NULL; AKN_ERR_STATE when already active.
 */
akn_err_t akn_gatt_ctrl_connect(akn_gatt_ctrl_t *c, uint32_t now_ms);

/*
 * CONNECTING -> DISCOVERING at now_ms, starting the discovery timeout deadline.
 * AKN_ERR_INVALID_ARG for NULL; AKN_ERR_STATE in any other state.
 */
akn_err_t akn_gatt_ctrl_connected(akn_gatt_ctrl_t *c, uint32_t now_ms);

/*
 * DISCOVERING -> READY. AKN_ERR_INVALID_ARG for NULL; AKN_ERR_STATE otherwise.
 */
akn_err_t akn_gatt_ctrl_discovered(akn_gatt_ctrl_t *c);

/*
 * Advance time: CONNECTING or DISCOVERING past its deadline -> DISCONNECTED
 * with reason TIMEOUT. Returns true when this call caused the timeout
 * transition, false otherwise (including NULL/IDLE/READY/DISCONNECTED).
 * Deadline arithmetic is wrap-safe for intervals under 2^31 ms.
 */
bool akn_gatt_ctrl_tick(akn_gatt_ctrl_t *c, uint32_t now_ms);

/*
 * User cancel: CONNECTING/DISCOVERING/READY -> DISCONNECTED with reason USER.
 * Returns true when the state changed; IDLE/DISCONNECTED are unchanged.
 */
bool akn_gatt_ctrl_cancel(akn_gatt_ctrl_t *c);

/*
 * Link lost or failed: CONNECTING/DISCOVERING/READY -> DISCONNECTED with the
 * given reason (NONE is treated as ERROR). Returns true when state changed.
 */
bool akn_gatt_ctrl_disconnected(akn_gatt_ctrl_t *c, akn_gatt_disconnect_reason_t reason);

/* Static labels, never NULL. */
const char *akn_gatt_state_str(akn_gatt_state_t state);
const char *akn_gatt_disconnect_reason_str(akn_gatt_disconnect_reason_t reason);
