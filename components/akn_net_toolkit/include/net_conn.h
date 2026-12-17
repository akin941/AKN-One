/*
 * net_conn.h — pure STA connection state machine, credential validation and
 * Wi-Fi reason mapping (TASKS.md AKN-0016). No ESP-IDF or lwIP headers.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NET_CONN_SSID_MAX     32u
#define NET_CONN_PASSWORD_MAX 63u
#define NET_CONN_TIMEOUT_MS   15000u

typedef enum {
    NET_CONN_IDLE = 0,
    NET_CONN_CONNECTING,
    NET_CONN_CONNECTED,
    NET_CONN_FAILED,
    NET_CONN_DISCONNECTED,
} net_conn_state_t;

typedef enum {
    NET_CONN_ERR_NONE = 0,
    NET_CONN_ERR_WRONG_PASSWORD,
    NET_CONN_ERR_NO_AP,
    NET_CONN_ERR_TIMEOUT,
    NET_CONN_ERR_FAILED,
} net_conn_error_t;

typedef struct {
    net_conn_state_t state;
    net_conn_error_t error;
    uint64_t started_us;
    uint32_t timeout_ms;
} net_conn_t;

/* Zero the machine and set the connect timeout (0 -> NET_CONN_TIMEOUT_MS,
 * clamped to 1000..120000 ms). */
void net_conn_init(net_conn_t *c, uint32_t timeout_ms);

/* Start connecting; only from IDLE/FAILED/DISCONNECTED/CONNECTED. */
akn_err_t net_conn_begin(net_conn_t *c, uint64_t now_us);

/* Advance the timeout at now_us; returns the resulting state. */
net_conn_state_t net_conn_tick(net_conn_t *c, uint64_t now_us);

void net_conn_on_connected(net_conn_t *c, uint64_t now_us);
void net_conn_on_disconnected(net_conn_t *c, uint64_t now_us, int reason);
void net_conn_fail(net_conn_t *c, net_conn_error_t error);

/* SSID: 1..32 bytes, no NUL/control characters. Password: 0 (open) or 8..63. */
akn_err_t net_conn_validate_ssid(const char *ssid, size_t len);
akn_err_t net_conn_validate_password(const char *password);

/* Standard 802.11 reason codes -> user-facing error class. */
net_conn_error_t net_conn_reason_to_error(int reason);

const char *net_conn_state_str(net_conn_state_t state);
const char *net_conn_error_str(net_conn_error_t error);

/* "A", "AAAA", "PTR" and "OK"/"NXDOMAIN"... live in net_dns_codec. */
