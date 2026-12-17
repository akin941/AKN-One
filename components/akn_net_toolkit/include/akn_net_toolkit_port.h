/*
 * akn_net_toolkit_port.h — target port API for the Network Toolkit
 * (TASKS.md AKN-0016, ADR-0065): station-mode connect, ping, ARP table,
 * TCP connect probe and DNS lookup over lwIP/esp_wifi. Target-only; no
 * ESP-IDF header is exposed here, so host UI tests substitute this API with
 * a fake port. Nothing starts at boot.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "net_dns_codec.h"
#include "net_http.h"
#include "net_tls_fmt.h"

#define AKN_NET_SSID_MAX     32u
#define AKN_NET_PASSWORD_MAX 64u /* incl. NUL */
#define AKN_NET_ARP_MAX      16u

typedef enum {
    AKN_NET_STATE_IDLE = 0,
    AKN_NET_STATE_CONNECTING,
    AKN_NET_STATE_CONNECTED,
    AKN_NET_STATE_FAILED,
    AKN_NET_STATE_DISCONNECTED,
} akn_net_state_t;

typedef enum {
    AKN_NET_ERR_NONE = 0,
    AKN_NET_ERR_WRONG_PASSWORD,
    AKN_NET_ERR_NO_AP,
    AKN_NET_ERR_TIMEOUT,
    AKN_NET_ERR_FAILED,
    AKN_NET_ERR_BAD_CONFIG,
} akn_net_error_t;

typedef struct {
    uint32_t ip;      /* host order, 0 when not connected */
    uint8_t prefix;   /* netmask prefix length */
    uint32_t gateway; /* host order */
    uint32_t dns;     /* host order, 0 when none learned */
} akn_net_ip_info_t;

typedef struct {
    uint32_t ip;      /* host order */
    uint8_t mac[6];
} akn_net_arp_entry_t;

/*
 * Bring the radio up in WIFI_MODE_STA with the operator's credentials and
 * start one connection attempt. ssid 1..32 bytes; password empty (open) or
 * 8..63 bytes. AKN_ERR_INVALID_ARG for bad credentials, AKN_ERR_STATE while
 * already open, AKN_ERR_IO if the radio does not come up.
 */
akn_err_t akn_net_open(const char *ssid, const char *password);

/* Disconnect and bring the radio to idle (stop + deinit + netif destroy).
 * Safe whether or not open; idempotent. */
void akn_net_close(void);

/* Current connection state; drives the pure timeout state machine. */
akn_net_state_t akn_net_state(void);
akn_net_error_t akn_net_error(void);

/* Connected address/prefix/gateway/DNS; AKN_ERR_STATE when not connected. */
akn_err_t akn_net_ip_info(akn_net_ip_info_t *out);
/* Connected IPv4 as "a.b.c.d"; AKN_ERR_STATE when not connected. */
akn_err_t akn_net_ip(char *out, size_t n);

/* One bounded ICMP echo (esp_ping): AKN_OK with *rtt_us, or AKN_ERR_TIMEOUT. */
akn_err_t akn_net_ping(uint32_t ip, uint32_t timeout_ms, uint32_t *rtt_us);

/* Snapshot of lwIP's ARP table: AKN_OK with 0..max stored entries. */
akn_err_t akn_net_arp_table(akn_net_arp_entry_t *out, size_t max, size_t *count);

/*
 * Bounded TCP connect probe: *open true on a completed handshake, false on
 * refusal/close; AKN_ERR_TIMEOUT when the timeout expires; AKN_ERR_IO on a
 * socket error. timeout_ms 50..2000 (clamped in the port).
 */
akn_err_t akn_net_tcp_connect(uint32_t ip, uint16_t port, uint32_t timeout_ms, bool *open);

/*
 * DNS lookup over UDP/53 with the pure codec (A/AAAA/PTR), using the DNS
 * server learned from DHCP. AKN_OK with the parsed response (including
 * NXDOMAIN), AKN_ERR_TIMEOUT, AKN_ERR_STATE when no server/connection, or
 * AKN_ERR_IO. Bounded by timeout_ms.
 */
akn_err_t akn_net_dns_lookup(const char *name, net_dns_type_t type, uint32_t timeout_ms,
                             net_dns_response_t *out);

/* DNS server used for lookups (host order), 0 when none. */
uint32_t akn_net_dns_server(void);

/* ---- HTTP client and TLS certificate inspection (AKN-0017, ADR-0066) --------- */

/* Polled between I/O slices; true asks the port to stop promptly. */
typedef bool (*akn_net_cancel_fn)(void *ctx);

typedef struct {
    char host[NET_HTTP_HOST_MAX]; /* hostname or dotted IPv4 */
    char path[NET_HTTP_PATH_MAX]; /* "/" or "/..." */
    uint16_t port;
    bool tls;                     /* HTTPS through mbedTLS (no verification) */
    net_http_method_t method;
    uint32_t connect_timeout_ms;  /* 100..15000 */
    uint32_t read_timeout_ms;     /* 100..15000 (bounded read/handshake total) */
    uint32_t dns_timeout_ms;      /* 100..10000 */
} akn_net_http_request_t;

typedef struct {
    net_http_error_t error;       /* NET_HTTP_ERR_NONE on a parsed response */
    net_http_response_t response;
    uint32_t elapsed_ms;
} akn_net_http_result_t;

/*
 * Bounded HTTP/HTTPS request on the open station. Resolves host with the
 * component's DNS codec (IPv4 literals skip DNS), opens a TCP connection,
 * optionally performs an mbedTLS handshake with SNI and verification
 * disabled (inspection posture: no CA trust store changes; callers report
 * "verify: not verified (inspection)"), sends one GET/HEAD with
 * Connection: close and parses the response with net_http_parse_response.
 * Connect, read and DNS are bounded by their timeouts; cancel is polled in
 * 100 ms I/O slices and yields NET_HTTP_ERR_STOPPED. Operationally the
 * function fills out->error and returns AKN_OK; AKN_ERR_INVALID_ARG only for
 * bad arguments.
 */
akn_err_t akn_net_http_request(const akn_net_http_request_t *req, akn_net_cancel_fn cancel,
                               void *cancel_ctx, akn_net_http_result_t *out);

typedef struct {
    char host[NET_HTTP_HOST_MAX];
    uint16_t port;               /* default 443 for the TLS tool */
    uint32_t connect_timeout_ms; /* 100..15000 */
    uint32_t read_timeout_ms;    /* 100..15000 (handshake bound) */
    uint32_t dns_timeout_ms;     /* 100..10000 */
} akn_net_tls_request_t;

typedef struct {
    net_http_error_t error; /* DNS/connect/timeout/TLS/stopped/no conn/none */
    net_tls_info_t info;
    uint32_t elapsed_ms;
} akn_net_tls_result_t;

/*
 * TLS certificate inspection of host:port on the open station: resolve with
 * the DNS codec, TCP connect, mbedTLS client handshake with SNI and
 * MBEDTLS_SSL_VERIFY_NONE (inspection only — no trust store reads/writes and
 * no certificate installation; the result reports verify: not verified
 * (inspection)), then extract bounded leaf metadata (subject, issuer,
 * validity, SAN DNS names, key type/bits) and the chain summary into
 * out->info. Bounded by the timeouts and cancellable in 100 ms slices.
 */
akn_err_t akn_net_tls_inspect(const akn_net_tls_request_t *req, akn_net_cancel_fn cancel,
                              void *cancel_ctx, akn_net_tls_result_t *out);
