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
