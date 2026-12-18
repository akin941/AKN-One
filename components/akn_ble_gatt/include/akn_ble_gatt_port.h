/*
 * akn_ble_gatt_port.h — NimBLE GATT client port for akn_ble_gatt
 * (TASKS.md AKN-0012 AC 1/2, ADR-0062). Target-only: declare the connect,
 * service/characteristic discovery, optional single characteristic read and
 * clean disconnect implemented in port/ble_gatt_port.c over the NimBLE stack.
 * The emulator radio test image substitutes this component with a fake port.
 *
 * The port never starts at boot. It is brought up lazily on the first
 * connect and reuses the observer transport's NimBLE session when already
 * up. There is no write, notify-subscribe or pairing call in this API: read
 * is the only GATT procedure exposed and only after explicit user request.
 * The single-radio arbiter keeps the passive scan off while connecting.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_ble_gatt.h"
#include "akn_err.h"

typedef enum {
    AKN_GATT_PORT_IDLE = 0,
    AKN_GATT_PORT_CONNECTING,
    AKN_GATT_PORT_DISCOVERING,
    AKN_GATT_PORT_READY,
    AKN_GATT_PORT_DISCONNECTED,
} akn_gatt_port_state_t;

typedef enum {
    AKN_GATT_PORT_REASON_NONE = 0,
    AKN_GATT_PORT_REASON_USER,
    AKN_GATT_PORT_REASON_TIMEOUT,
    AKN_GATT_PORT_REASON_REMOTE,
    AKN_GATT_PORT_REASON_ERROR,
} akn_gatt_port_reason_t;

typedef struct {
    akn_gatt_port_state_t state;
    akn_gatt_port_reason_t reason;
    bool read_pending;
    uint32_t read_seq; /* incremented on every completed (ok or failed) read */
    bool read_ok;
    uint16_t read_handle;
    uint8_t read_len;
    uint8_t read_data[AKN_GATT_VALUE_MAX];
} akn_gatt_port_status_t;

/*
 * Connect to addr[6] (NimBLE little-endian address bytes, as ble_svc stores
 * them) of type addr_type (0 public, 1 random, ...) and discover all primary
 * services and their characteristics in the background. Resets the stored
 * model and read result. AKN_OK once the attempt is started; AKN_ERR_INVALID_ARG
 * for bad input, AKN_ERR_BUSY while a connection is already active,
 * AKN_ERR_STATE when the host cannot synchronise, AKN_ERR_IO when the stack
 * rejects the request.
 */
akn_err_t akn_ble_gatt_port_connect(const uint8_t addr[6], uint8_t addr_type);

/*
 * Cancel an active connection attempt or terminate an established link
 * (immediate BACK/timeout path). Safe when not connected.
 */
void akn_ble_gatt_port_cancel(void);

/*
 * Read the characteristic value at value_handle (one explicit read request).
 * AKN_OK when the read was submitted; its completion is reported through
 * status.read_seq/read_ok/read_len/read_data. AKN_ERR_INVALID_ARG for a zero
 * handle, AKN_ERR_STATE unless READY with no read in flight, AKN_ERR_IO when
 * the stack rejects the request.
 */
akn_err_t akn_ble_gatt_port_read(uint16_t value_handle);

/* Consistent snapshot of the port state/read result. NULL is ignored. */
void akn_ble_gatt_port_status_copy(akn_gatt_port_status_t *out);

/*
 * Copy the discovered service/characteristic model. Returns true when the
 * snapshot was copied from a READY port; false (and leaves out zeroed) when
 * out is NULL or discovery is not complete.
 */
bool akn_ble_gatt_port_model_copy(akn_gatt_model_t *out);

/* ---- Connection-flood attempt seam (AKN-0024, ADR-0073) ------------------ */

#define AKN_GATT_CONN_ATTEMPT_MIN_TIMEOUT_MS 1000u
#define AKN_GATT_CONN_ATTEMPT_MAX_TIMEOUT_MS 5000u

typedef enum {
    AKN_GATT_CONN_RESULT_NONE = 0,
    AKN_GATT_CONN_RESULT_CONNECTED, /* link came up, then the port dropped it at once */
    AKN_GATT_CONN_RESULT_FAILED,
    AKN_GATT_CONN_RESULT_TIMEOUT,
} akn_gatt_conn_result_t;

typedef struct {
    bool active;
    uint32_t result_seq; /* incremented on every completed (ok or failed) attempt */
    akn_gatt_conn_result_t result;
} akn_gatt_conn_status_t;

/*
 * Start one lightweight connection attempt to addr[6]/addr_type with
 * timeout_ms (1000..5000). Unlike akn_ble_gatt_port_connect() this performs
 * no service discovery: when the link completes the port immediately
 * terminates it and reports AKN_GATT_CONN_RESULT_CONNECTED; a failed or timed
 * out attempt reports FAILED/TIMEOUT. AKN_OK once started; AKN_ERR_INVALID_ARG
 * for bad input; AKN_ERR_BUSY while a GATT connection or another attempt is
 * active; AKN_ERR_STATE when the host cannot synchronise; AKN_ERR_IO when the
 * stack rejects the request.
 */
akn_err_t akn_ble_gatt_port_conn_attempt(const uint8_t addr[6], uint8_t addr_type,
                                         uint32_t timeout_ms);

/* Cancel the active connection attempt or terminate its short-lived link. */
void akn_ble_gatt_port_conn_cancel(void);

/* Consistent snapshot of the connection-attempt state/result (NULL ignored). */
void akn_ble_gatt_port_conn_status_copy(akn_gatt_conn_status_t *out);
