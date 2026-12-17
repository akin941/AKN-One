/*
 * net_portscan.c — pure bounded TCP port-scan plan and result list
 * (TASKS.md AKN-0016). Host-testable.
 */
#include "net_portscan.h"

#include <string.h>

akn_err_t net_portscan_parse_range(const char *text, uint16_t *first, uint16_t *last)
{
    if (text == NULL || first == NULL || last == NULL || text[0] == '\0') {
        return AKN_ERR_INVALID_ARG;
    }
    const char *p = text;
    uint32_t a = 0u;
    unsigned digits = 0u;
    while (*p >= '0' && *p <= '9') {
        if (digits >= 5u) {
            return AKN_ERR_INVALID_ARG;
        }
        a = a * 10u + (uint32_t)(*p - '0');
        if (a > 65535u) {
            return AKN_ERR_INVALID_ARG;
        }
        digits++;
        p++;
    }
    if (digits == 0u || a == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t b = a;
    if (*p == '-') {
        p++;
        digits = 0u;
        b = 0u;
        while (*p >= '0' && *p <= '9') {
            if (digits >= 5u) {
                return AKN_ERR_INVALID_ARG;
            }
            b = b * 10u + (uint32_t)(*p - '0');
            if (b > 65535u) {
                return AKN_ERR_INVALID_ARG;
            }
            digits++;
            p++;
        }
        if (digits == 0u || b == 0u) {
            return AKN_ERR_INVALID_ARG;
        }
    }
    if (*p != '\0' || b < a) {
        return AKN_ERR_INVALID_ARG;
    }
    *first = (uint16_t)a;
    *last = (uint16_t)b;
    return AKN_OK;
}

akn_err_t net_portscan_plan_init(net_portscan_plan_t *p, uint32_t host, uint16_t first,
                                 uint16_t last, uint32_t timeout_ms, uint16_t max_ports)
{
    if (p == NULL || host == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (first == 0u || last < first) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t count = (uint32_t)last - (uint32_t)first + 1u;
    if (count > NET_TOOLKIT_PORT_RANGE_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (timeout_ms < NET_TOOLKIT_PORT_TIMEOUT_MIN_MS ||
        timeout_ms > NET_TOOLKIT_PORT_TIMEOUT_MAX_MS) {
        return AKN_ERR_INVALID_ARG;
    }
    if (max_ports == 0u || max_ports > NET_TOOLKIT_PORT_RANGE_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    uint16_t total = count < max_ports ? (uint16_t)count : max_ports;
    *p = (net_portscan_plan_t){
        .host = host,
        .first_port = first,
        .last_port = last,
        .next_port = first,
        .total = total,
        .scanned = 0u,
        .max_ports = max_ports,
        .timeout_ms = timeout_ms,
    };
    return AKN_OK;
}

bool net_portscan_plan_next(net_portscan_plan_t *p, uint16_t *port)
{
    if (p == NULL || port == NULL || p->scanned >= p->total) {
        return false;
    }
    *port = p->next_port;
    if (p->next_port < 65535u) {
        p->next_port++;
    }
    p->scanned++;
    return true;
}

uint16_t net_portscan_plan_remaining(const net_portscan_plan_t *p)
{
    if (p == NULL || p->scanned >= p->total) {
        return 0u;
    }
    return (uint16_t)(p->total - p->scanned);
}

void net_portscan_result_init(net_portscan_result_t *r)
{
    if (r != NULL) {
        memset(r, 0, sizeof(*r));
    }
}

bool net_portscan_result_record(net_portscan_result_t *r, uint32_t ip, uint16_t port,
                                net_port_outcome_t outcome)
{
    if (r == NULL) {
        return false;
    }
    r->scanned++;
    switch (outcome) {
        case NET_PORT_CLOSED:
            r->closed++;
            return true;
        case NET_PORT_TIMEOUT:
            r->timeouts++;
            return true;
        case NET_PORT_ERROR:
            r->errors++;
            return true;
        case NET_PORT_OPEN:
            r->open++;
            if (r->count >= NET_TOOLKIT_OPEN_PORTS_MAX) {
                return false;
            }
            r->ports[r->count] = (net_open_port_t){.ip = ip, .port = port};
            r->count++;
            return true;
    }
    return false;
}
