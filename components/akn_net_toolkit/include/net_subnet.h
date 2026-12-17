/*
 * net_subnet.h — pure IPv4 subnet math and bounded ping-sweep plan
 * (TASKS.md AKN-0016). No ESP-IDF or lwIP headers; host-testable.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/* A sweep is bounded to a /24-equivalent (254 usable addresses). */
#define NET_TOOLKIT_MAX_SWEEP_HOSTS 254u
#define NET_TOOLKIT_MAX_LIVE_HOSTS  64u

typedef struct {
    uint32_t ip;        /* host order: 192.168.1.1 == 0xC0A80101 */
    uint8_t prefix;     /* 0..32 */
    uint32_t mask;      /* host order */
    uint32_t network;
    uint32_t broadcast;
    uint32_t first_host;
    uint32_t last_host;
    uint32_t host_count; /* usable host addresses */
} net_subnet_t;

/* Parse "a.b.c.d" into host-order IPv4. False on bad syntax/range/NULL. */
bool net_ipv4_parse(const char *s, uint32_t *out);

/* Format host-order IPv4 as "a.b.c.d". AKN_ERR_INVALID_ARG for NULL/small buffer. */
akn_err_t net_ipv4_format(uint32_t ip, char *out, size_t n);

/* Dotted-quad mask ("255.255.255.0"); false unless contiguous ones. */
bool net_mask_parse(const char *s, uint32_t *out);
bool net_mask_valid(uint32_t mask);
/* Leading-one count (0..32), or 0xFF when mask is not contiguous. */
uint8_t net_prefix_from_mask(uint32_t mask);

/* Parse a prefix length or dotted mask: "24" or "255.255.255.0". */
bool net_prefix_or_mask_parse(const char *s, uint8_t *prefix, uint32_t *mask);

/* "a.b.c.d/p" (prefix 0..32). Also accepts a bare address as /32. */
akn_err_t net_subnet_from_cidr(const char *cidr, net_subnet_t *out);
akn_err_t net_subnet_from_mask(const char *ip, const char *mask, net_subnet_t *out);
akn_err_t net_subnet_from_ip_prefix(uint32_t ip, uint8_t prefix, net_subnet_t *out);

typedef struct {
    net_subnet_t subnet;
    uint32_t next;   /* next host to hand out */
    uint32_t total;  /* addresses in this plan (<= max_hosts) */
    uint32_t issued;
    uint32_t max_hosts;
} net_sweep_plan_t;

/*
 * Build a sweep plan for `subnet`: rejects NULL, max_hosts outside
 * 1..NET_TOOLKIT_MAX_SWEEP_HOSTS, or a subnet larger than /24
 * (host_count > 254). At most max_hosts addresses are issued, starting at
 * first_host.
 */
akn_err_t net_sweep_plan_init(net_sweep_plan_t *plan, const net_subnet_t *subnet,
                              uint32_t max_hosts);

/* Next target address, or false when the plan is exhausted. */
bool net_sweep_plan_next(net_sweep_plan_t *plan, uint32_t *ip);
uint32_t net_sweep_plan_remaining(const net_sweep_plan_t *plan);

typedef struct {
    uint32_t ip;
    uint32_t rtt_us;
} net_live_host_t;

typedef struct {
    net_live_host_t hosts[NET_TOOLKIT_MAX_LIVE_HOSTS];
    uint32_t count;    /* entries stored (<= NET_TOOLKIT_MAX_LIVE_HOSTS) */
    uint32_t probes;   /* targets probed */
    uint32_t live;     /* live hosts seen (may exceed count) */
    uint32_t timeouts;
    uint32_t errors;
} net_sweep_result_t;

void net_sweep_result_init(net_sweep_result_t *r);
/* Record a live host; returns false when the bounded list is full (live still counts). */
bool net_sweep_result_add(net_sweep_result_t *r, uint32_t ip, uint32_t rtt_us);
