/*
 * net_portscan.h — pure bounded TCP port-scan plan and result list
 * (TASKS.md AKN-0016). No ESP-IDF or lwIP headers; host-testable.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

#define NET_TOOLKIT_PORT_RANGE_MAX 1024u /* ports per scan */
#define NET_TOOLKIT_OPEN_PORTS_MAX 64u   /* open ports stored */
#define NET_TOOLKIT_PORT_TIMEOUT_MIN_MS 50u
#define NET_TOOLKIT_PORT_TIMEOUT_MAX_MS 2000u

typedef struct {
    uint32_t host;       /* host-order IPv4 target */
    uint16_t first_port;
    uint16_t last_port;
    uint16_t next_port;
    uint16_t total;      /* ports in this plan (<= max_ports) */
    uint16_t scanned;
    uint16_t max_ports;
    uint32_t timeout_ms;
} net_portscan_plan_t;

/* "80", "1-1024": 1..65535, first <= last. */
akn_err_t net_portscan_parse_range(const char *text, uint16_t *first, uint16_t *last);

/*
 * Build a bounded scan plan: host must be non-zero, ports 1..65535 with
 * first <= last, range length <= NET_TOOLKIT_PORT_RANGE_MAX, timeout inside
 * 50..2000 ms, max_ports 1..NET_TOOLKIT_PORT_RANGE_MAX.
 */
akn_err_t net_portscan_plan_init(net_portscan_plan_t *p, uint32_t host, uint16_t first,
                                 uint16_t last, uint32_t timeout_ms, uint16_t max_ports);

bool net_portscan_plan_next(net_portscan_plan_t *p, uint16_t *port);
uint16_t net_portscan_plan_remaining(const net_portscan_plan_t *p);

typedef enum {
    NET_PORT_CLOSED = 0,
    NET_PORT_OPEN,
    NET_PORT_TIMEOUT,
    NET_PORT_ERROR,
} net_port_outcome_t;

typedef struct {
    uint32_t ip;
    uint16_t port;
} net_open_port_t;

typedef struct {
    net_open_port_t ports[NET_TOOLKIT_OPEN_PORTS_MAX];
    uint32_t count;    /* open ports stored */
    uint32_t scanned;
    uint32_t open;
    uint32_t closed;
    uint32_t timeouts;
    uint32_t errors;
} net_portscan_result_t;

void net_portscan_result_init(net_portscan_result_t *r);
/*
 * Record one probe outcome. CLOSED/TIMEOUT/ERROR only update the scanned and
 * outcome counters (true). OPEN increments open, stores the port while the
 * bounded list has room (false when full, open still incremented).
 */
bool net_portscan_result_record(net_portscan_result_t *r, uint32_t ip, uint16_t port,
                                net_port_outcome_t outcome);
