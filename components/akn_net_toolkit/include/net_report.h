/*
 * net_report.h — the documented `akn-net 1` result report assembled from
 * the toolkit's bounded result structures (docs/net-format.md), plus the
 * net_NNNN.txt name helpers (TASKS.md AKN-0016). Pure; host-testable.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_net_toolkit_port.h"
#include "net_dns_codec.h"
#include "net_portscan.h"
#include "net_subnet.h"

typedef struct {
    bool has_local;
    uint32_t local_ip;
    bool has_subnet;
    net_subnet_t subnet;
    bool has_ping;
    net_subnet_t ping_subnet;
    net_sweep_result_t ping;
    bool has_arp;
    uint32_t arp_count;
    akn_net_arp_entry_t arp[AKN_NET_ARP_MAX];
    bool has_ports;
    uint32_t port_host;
    net_portscan_result_t ports;
    bool has_dns;
    net_dns_type_t dns_type;
    bool dns_ok;
    net_dns_response_t dns;
    akn_err_t dns_err;
} net_report_t;

void net_report_init(net_report_t *r);
/* True when at least one result section is present. */
bool net_report_has_data(const net_report_t *r);

/*
 * Format the report as `akn-net 1` text. Writes at most cap-1 bytes plus
 * NUL and sets *len; AKN_ERR_NO_SPACE when the buffer is too small.
 */
akn_err_t net_report_format(const net_report_t *r, char *out, size_t cap, size_t *len);

/* "net_0001.txt" from the highest number seen (0 -> 0001). */
void net_report_next_name(uint32_t max_seen, char *out, size_t n);
/* Extract the number from a `net_NNNN.txt` file name; false otherwise. */
bool net_report_parse_name(const char *name, uint32_t *number);
