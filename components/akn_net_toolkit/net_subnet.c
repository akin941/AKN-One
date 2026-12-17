/*
 * net_subnet.c — pure IPv4 subnet math and bounded ping-sweep plan
 * (TASKS.md AKN-0016). Host-testable; no ESP-IDF/lwIP headers.
 */
#include "net_subnet.h"

#include <stdio.h>
#include <string.h>

static bool parse_u32(const char *s, size_t *pos, unsigned max_digits, unsigned max_val,
                      uint32_t *out)
{
    size_t start = *pos;
    uint32_t v = 0u;
    size_t digits = 0u;
    while (s[*pos] >= '0' && s[*pos] <= '9') {
        if (digits >= max_digits) {
            return false;
        }
        v = v * 10u + (uint32_t)(s[*pos] - '0');
        if (v > max_val) {
            return false;
        }
        digits++;
        (*pos)++;
    }
    if (digits == 0u || *pos == start) {
        return false;
    }
    if (digits > 1u && s[start] == '0') {
        return false;
    }
    *out = v;
    return true;
}

bool net_ipv4_parse(const char *s, uint32_t *out)
{
    if (s == NULL || out == NULL) {
        return false;
    }
    size_t pos = 0u;
    uint32_t octets[4];
    for (size_t i = 0u; i < 4u; i++) {
        if (!parse_u32(s, &pos, 3u, 255u, &octets[i])) {
            return false;
        }
        if (i < 3u) {
            if (s[pos] != '.') {
                return false;
            }
            pos++;
        }
    }
    if (s[pos] != '\0') {
        return false;
    }
    *out = (octets[0] << 24) | (octets[1] << 16) | (octets[2] << 8) | octets[3];
    return true;
}

akn_err_t net_ipv4_format(uint32_t ip, char *out, size_t n)
{
    if (out == NULL || n < 8u) {
        return AKN_ERR_INVALID_ARG;
    }
    unsigned a = (unsigned)((ip >> 24) & 0xFFu);
    unsigned b = (unsigned)((ip >> 16) & 0xFFu);
    unsigned c = (unsigned)((ip >> 8) & 0xFFu);
    unsigned d = (unsigned)(ip & 0xFFu);
    int w = snprintf(out, n, "%u.%u.%u.%u", a, b, c, d);
    if (w < 0 || (size_t)w >= n) {
        return AKN_ERR_NO_SPACE;
    }
    return AKN_OK;
}

bool net_mask_valid(uint32_t mask)
{
    uint32_t inv = ~mask;
    return (inv & (inv + 1u)) == 0u;
}

uint8_t net_prefix_from_mask(uint32_t mask)
{
    if (!net_mask_valid(mask)) {
        return 0xFFu;
    }
    uint8_t p = 0u;
    while ((mask & 0x80000000u) != 0u) {
        p++;
        mask <<= 1;
    }
    return p;
}

bool net_mask_parse(const char *s, uint32_t *out)
{
    uint32_t m = 0u;
    if (s == NULL || out == NULL || !net_ipv4_parse(s, &m)) {
        return false;
    }
    if (!net_mask_valid(m)) {
        return false;
    }
    *out = m;
    return true;
}

bool net_prefix_or_mask_parse(const char *s, uint8_t *prefix, uint32_t *mask)
{
    if (s == NULL || prefix == NULL || mask == NULL || s[0] == '\0') {
        return false;
    }
    if (strchr(s, '.') != NULL) {
        uint32_t m = 0u;
        if (!net_mask_parse(s, &m)) {
            return false;
        }
        *mask = m;
        *prefix = net_prefix_from_mask(m);
        return true;
    }
    size_t pos = 0u;
    uint32_t p = 0u;
    if (!parse_u32(s, &pos, 2u, 32u, &p) || s[pos] != '\0') {
        return false;
    }
    uint32_t m = (p == 0u) ? 0u : (0xFFFFFFFFu << (32u - p));
    *prefix = (uint8_t)p;
    *mask = m;
    return true;
}

static akn_err_t fill_subnet(uint32_t ip, uint8_t prefix, net_subnet_t *out)
{
    if (out == NULL || prefix > 32u) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t mask = (prefix == 0u) ? 0u : (0xFFFFFFFFu << (32u - prefix));
    uint32_t network = ip & mask;
    uint32_t broadcast = network | ~mask;
    uint32_t first;
    uint32_t last;
    uint32_t hosts;
    if (prefix == 32u) {
        first = network;
        last = network;
        hosts = 1u;
    } else if (prefix == 31u) {
        first = network;
        last = broadcast;
        hosts = 2u;
    } else {
        uint64_t block = 1ULL << (32u - prefix);
        first = network + 1u;
        last = broadcast - 1u;
        hosts = (uint32_t)(block - 2ULL);
    }
    *out = (net_subnet_t){
        .ip = ip,
        .prefix = prefix,
        .mask = mask,
        .network = network,
        .broadcast = broadcast,
        .first_host = first,
        .last_host = last,
        .host_count = hosts,
    };
    return AKN_OK;
}

akn_err_t net_subnet_from_ip_prefix(uint32_t ip, uint8_t prefix, net_subnet_t *out)
{
    return fill_subnet(ip, prefix, out);
}

akn_err_t net_subnet_from_cidr(const char *cidr, net_subnet_t *out)
{
    if (cidr == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    const char *slash = strchr(cidr, '/');
    if (slash == NULL) {
        uint32_t ip = 0u;
        if (!net_ipv4_parse(cidr, &ip)) {
            return AKN_ERR_INVALID_ARG;
        }
        return fill_subnet(ip, 32u, out);
    }
    size_t ip_len = (size_t)(slash - cidr);
    if (ip_len == 0u || ip_len >= 16u) {
        return AKN_ERR_INVALID_ARG;
    }
    char ip_buf[16];
    memcpy(ip_buf, cidr, ip_len);
    ip_buf[ip_len] = '\0';
    uint32_t ip = 0u;
    if (!net_ipv4_parse(ip_buf, &ip)) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t pos = 0u;
    uint32_t p = 0u;
    /* parse_u32 needs a leading position; parse the prefix text directly. */
    const char *ps = slash + 1;
    pos = 0u;
    if (!parse_u32(ps, &pos, 2u, 32u, &p) || ps[pos] != '\0') {
        return AKN_ERR_INVALID_ARG;
    }
    return fill_subnet(ip, (uint8_t)p, out);
}

akn_err_t net_subnet_from_mask(const char *ip, const char *mask, net_subnet_t *out)
{
    if (ip == NULL || mask == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t addr = 0u;
    uint32_t m = 0u;
    if (!net_ipv4_parse(ip, &addr)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (strchr(mask, '.') != NULL) {
        if (!net_mask_parse(mask, &m)) {
            return AKN_ERR_INVALID_ARG;
        }
        return fill_subnet(addr, net_prefix_from_mask(m), out);
    }
    uint8_t prefix = 0u;
    if (!net_prefix_or_mask_parse(mask, &prefix, &m)) {
        return AKN_ERR_INVALID_ARG;
    }
    return fill_subnet(addr, prefix, out);
}

akn_err_t net_sweep_plan_init(net_sweep_plan_t *plan, const net_subnet_t *subnet,
                              uint32_t max_hosts)
{
    if (plan == NULL || subnet == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (max_hosts == 0u || max_hosts > NET_TOOLKIT_MAX_SWEEP_HOSTS) {
        return AKN_ERR_INVALID_ARG;
    }
    if (subnet->host_count == 0u || subnet->host_count > NET_TOOLKIT_MAX_SWEEP_HOSTS) {
        return AKN_ERR_INVALID_ARG; /* larger than /24 */
    }
    uint32_t total = subnet->host_count < max_hosts ? subnet->host_count : max_hosts;
    *plan = (net_sweep_plan_t){
        .subnet = *subnet,
        .next = subnet->first_host,
        .total = total,
        .issued = 0u,
        .max_hosts = max_hosts,
    };
    return AKN_OK;
}

bool net_sweep_plan_next(net_sweep_plan_t *plan, uint32_t *ip)
{
    if (plan == NULL || ip == NULL || plan->issued >= plan->total) {
        return false;
    }
    *ip = plan->next;
    plan->next++;
    plan->issued++;
    return true;
}

uint32_t net_sweep_plan_remaining(const net_sweep_plan_t *plan)
{
    if (plan == NULL || plan->issued >= plan->total) {
        return 0u;
    }
    return plan->total - plan->issued;
}

void net_sweep_result_init(net_sweep_result_t *r)
{
    if (r != NULL) {
        memset(r, 0, sizeof(*r));
    }
}

bool net_sweep_result_add(net_sweep_result_t *r, uint32_t ip, uint32_t rtt_us)
{
    if (r == NULL) {
        return false;
    }
    r->live++;
    if (r->count >= NET_TOOLKIT_MAX_LIVE_HOSTS) {
        return false;
    }
    r->hosts[r->count] = (net_live_host_t){.ip = ip, .rtt_us = rtt_us};
    r->count++;
    return true;
}
