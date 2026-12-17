/*
 * net_conn.c — pure STA connection state machine, credential validation and
 * Wi-Fi reason mapping (TASKS.md AKN-0016). Host-testable.
 */
#include "net_conn.h"

#include <string.h>

void net_conn_init(net_conn_t *c, uint32_t timeout_ms)
{
    if (c == NULL) {
        return;
    }
    if (timeout_ms == 0u) {
        timeout_ms = NET_CONN_TIMEOUT_MS;
    }
    if (timeout_ms < 1000u) {
        timeout_ms = 1000u;
    }
    if (timeout_ms > 120000u) {
        timeout_ms = 120000u;
    }
    *c = (net_conn_t){
        .state = NET_CONN_IDLE,
        .error = NET_CONN_ERR_NONE,
        .started_us = 0u,
        .timeout_ms = timeout_ms,
    };
}

akn_err_t net_conn_begin(net_conn_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (c->state == NET_CONN_CONNECTING) {
        return AKN_ERR_STATE;
    }
    c->state = NET_CONN_CONNECTING;
    c->error = NET_CONN_ERR_NONE;
    c->started_us = now_us;
    return AKN_OK;
}

net_conn_state_t net_conn_tick(net_conn_t *c, uint64_t now_us)
{
    if (c == NULL) {
        return NET_CONN_IDLE;
    }
    if (c->state == NET_CONN_CONNECTING) {
        uint64_t limit = (uint64_t)c->timeout_ms * 1000u;
        if (now_us >= c->started_us && now_us - c->started_us >= limit) {
            c->state = NET_CONN_FAILED;
            c->error = NET_CONN_ERR_TIMEOUT;
        }
    }
    return c->state;
}

void net_conn_on_connected(net_conn_t *c, uint64_t now_us)
{
    (void)now_us;
    if (c == NULL) {
        return;
    }
    c->state = NET_CONN_CONNECTED;
    c->error = NET_CONN_ERR_NONE;
}

void net_conn_on_disconnected(net_conn_t *c, uint64_t now_us, int reason)
{
    (void)now_us;
    if (c == NULL) {
        return;
    }
    net_conn_error_t mapped = net_conn_reason_to_error(reason);
    if (c->state == NET_CONN_CONNECTED) {
        c->state = NET_CONN_DISCONNECTED;
        c->error = mapped;
    } else if (c->state == NET_CONN_CONNECTING) {
        c->state = NET_CONN_FAILED;
        c->error = mapped == NET_CONN_ERR_NONE ? NET_CONN_ERR_FAILED : mapped;
    } else {
        c->state = NET_CONN_DISCONNECTED;
        c->error = mapped;
    }
}

void net_conn_fail(net_conn_t *c, net_conn_error_t error)
{
    if (c == NULL) {
        return;
    }
    c->state = NET_CONN_FAILED;
    c->error = error == NET_CONN_ERR_NONE ? NET_CONN_ERR_FAILED : error;
}

akn_err_t net_conn_validate_ssid(const char *ssid, size_t len)
{
    if (ssid == NULL || len == 0u || len > NET_CONN_SSID_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    for (size_t i = 0u; i < len; i++) {
        unsigned char c = (unsigned char)ssid[i];
        if (c == 0u || c < 0x20u) {
            return AKN_ERR_INVALID_ARG;
        }
    }
    return AKN_OK;
}

akn_err_t net_conn_validate_password(const char *password)
{
    if (password == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t len = strlen(password);
    if (len == 0u) {
        return AKN_OK; /* open network */
    }
    if (len < 8u || len > NET_CONN_PASSWORD_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    return AKN_OK;
}

net_conn_error_t net_conn_reason_to_error(int reason)
{
    switch (reason) {
        case 2:   /* AUTH_EXPIRE */
        case 14:  /* MIC_FAILURE */
        case 15:  /* 4WAY_HANDSHAKE_TIMEOUT */
        case 202: /* AUTH_FAIL */
        case 203: /* ASSOC_FAIL */
        case 204: /* HANDSHAKE_TIMEOUT */
            return NET_CONN_ERR_WRONG_PASSWORD;
        case 201: /* NO_AP_FOUND */
        case 210: /* NO_AP_FOUND_W_COMPATIBLE_SECURITY */
        case 211: /* NO_AP_FOUND_IN_AUTHMODE_THRESHOLD */
        case 212: /* NO_AP_FOUND_IN_RSSI_THRESHOLD */
            return NET_CONN_ERR_NO_AP;
        case 200: /* BEACON_TIMEOUT */
            return NET_CONN_ERR_TIMEOUT;
        default:
            return NET_CONN_ERR_NONE;
    }
}

const char *net_conn_state_str(net_conn_state_t state)
{
    switch (state) {
        case NET_CONN_IDLE:
            return "idle";
        case NET_CONN_CONNECTING:
            return "connecting";
        case NET_CONN_CONNECTED:
            return "connected";
        case NET_CONN_FAILED:
            return "failed";
        case NET_CONN_DISCONNECTED:
            return "disconnected";
    }
    return "unknown";
}

const char *net_conn_error_str(net_conn_error_t error)
{
    switch (error) {
        case NET_CONN_ERR_NONE:
            return "none";
        case NET_CONN_ERR_WRONG_PASSWORD:
            return "wrong password";
        case NET_CONN_ERR_NO_AP:
            return "no AP";
        case NET_CONN_ERR_TIMEOUT:
            return "timeout";
        case NET_CONN_ERR_FAILED:
            return "failed";
    }
    return "failed";
}
