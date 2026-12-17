/*
 * net_fmt.h — pure result formatting for the Network Toolkit (TASKS.md
 * AKN-0016): port service hints, RTT, host/port, ARP and DNS answer lines.
 * No ESP-IDF or lwIP headers; host-testable.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "net_dns_codec.h"

/* Well-known service hint for a TCP port ("ssh", "http", ...), else "unknown". */
const char *net_service_hint(uint16_t port);

/* "0.4 ms" style: "<1 ms" below 1 ms, rounded whole milliseconds above. */
akn_err_t net_fmt_rtt(uint32_t rtt_us, char *out, size_t n);

/* "192.168.1.5  12 ms" */
akn_err_t net_fmt_live_host(uint32_t ip, uint32_t rtt_us, char *out, size_t n);

/* "192.168.1.5:443 https" */
akn_err_t net_fmt_open_port(uint32_t ip, uint16_t port, char *out, size_t n);

/* "192.168.1.5 aa:bb:cc:dd:ee:ff" */
akn_err_t net_fmt_arp_entry(uint32_t ip, const uint8_t mac[6], char *out, size_t n);

/* The answer's value only: dotted quad, IPv6 groups, or PTR name. */
akn_err_t net_fmt_dns_value(const net_dns_response_t *r, size_t index, char *out, size_t n);
