/*
 * net_report.c — the documented `akn-net 1` report formatter and
 * net_NNNN.txt name helpers (TASKS.md AKN-0016, docs/net-format.md).
 * Pure; host-testable.
 */
#include "net_report.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "net_fmt.h"

void net_report_init(net_report_t *r)
{
    if (r != NULL) {
        memset(r, 0, sizeof(*r));
    }
}

bool net_report_has_data(const net_report_t *r)
{
    if (r == NULL) {
        return false;
    }
    return r->has_local || r->has_subnet || r->has_ping || r->has_arp || r->has_ports ||
           r->has_dns;
}

typedef struct {
    char *buf;
    size_t cap;
    size_t len;
    bool overflow;
} out_t;

static void put(out_t *o, const char *s)
{
    if (o->overflow) {
        return;
    }
    size_t n = strlen(s);
    if (o->len + n + 1u > o->cap) {
        o->overflow = true;
        return;
    }
    memcpy(o->buf + o->len, s, n);
    o->len += n;
    o->buf[o->len] = '\0';
}

static void putf(out_t *o, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void putf(out_t *o, const char *fmt, ...)
{
    if (o->overflow) {
        return;
    }
    va_list ap;
    va_start(ap, fmt);
    int w = vsnprintf(o->buf + o->len, o->cap - o->len, fmt, ap);
    va_end(ap);
    if (w < 0 || (size_t)w >= o->cap - o->len) {
        o->overflow = true;
        return;
    }
    o->len += (size_t)w;
}

akn_err_t net_report_format(const net_report_t *r, char *out, size_t cap, size_t *len)
{
    if (r == NULL || out == NULL || cap == 0u || len == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    out_t o = {.buf = out, .cap = cap, .len = 0u, .overflow = false};
    out[0] = '\0';
    put(&o, "akn-net 1\n");
    if (r->has_local) {
        char ip[16];
        if (net_ipv4_format(r->local_ip, ip, sizeof ip) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        putf(&o, "local %s\n", ip);
    }
    if (r->has_subnet) {
        char net[16], bcast[16], first[16], last[16];
        if (net_ipv4_format(r->subnet.network, net, sizeof net) != AKN_OK ||
            net_ipv4_format(r->subnet.broadcast, bcast, sizeof bcast) != AKN_OK ||
            net_ipv4_format(r->subnet.first_host, first, sizeof first) != AKN_OK ||
            net_ipv4_format(r->subnet.last_host, last, sizeof last) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        putf(&o, "subnet %s/%u network %s broadcast %s range %s-%s hosts %lu\n", net,
             (unsigned)r->subnet.prefix, net, bcast, first, last,
             (unsigned long)r->subnet.host_count);
    }
    if (r->has_ping) {
        char net[16];
        if (net_ipv4_format(r->ping_subnet.network, net, sizeof net) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        putf(&o, "ping %s/%u probes %lu live %lu timeouts %lu\n", net,
             (unsigned)r->ping_subnet.prefix, (unsigned long)r->ping.probes,
             (unsigned long)r->ping.live, (unsigned long)r->ping.timeouts);
        for (uint32_t i = 0u; i < r->ping.count; i++) {
            char ip[16], rtt[16];
            if (net_ipv4_format(r->ping.hosts[i].ip, ip, sizeof ip) != AKN_OK ||
                net_fmt_rtt(r->ping.hosts[i].rtt_us, rtt, sizeof rtt) != AKN_OK) {
                return AKN_ERR_INVALID_ARG;
            }
            putf(&o, "host %s %s\n", ip, rtt);
        }
    }
    if (r->has_arp) {
        putf(&o, "arp %lu\n", (unsigned long)r->arp_count);
        for (uint32_t i = 0u; i < r->arp_count && i < AKN_NET_ARP_MAX; i++) {
            char line[48];
            if (net_fmt_arp_entry(r->arp[i].ip, r->arp[i].mac, line, sizeof line) != AKN_OK) {
                return AKN_ERR_INVALID_ARG;
            }
            putf(&o, "entry %s\n", line);
        }
    }
    if (r->has_ports) {
        char ip[16];
        if (net_ipv4_format(r->port_host, ip, sizeof ip) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
        putf(&o, "portscan %s scanned %lu open %lu\n", ip, (unsigned long)r->ports.scanned,
             (unsigned long)r->ports.open);
        for (uint32_t i = 0u; i < r->ports.count; i++) {
            char line[48];
            if (net_fmt_open_port(r->ports.ports[i].ip, r->ports.ports[i].port, line,
                                  sizeof line) != AKN_OK) {
                return AKN_ERR_INVALID_ARG;
            }
            putf(&o, "port %s\n", line);
        }
    }
    if (r->has_dns) {
        if (!r->dns_ok) {
            putf(&o, "dns %s error %s\n", net_dns_type_name(r->dns_type),
                 akn_err_str(r->dns_err));
        } else {
            putf(&o, "dns %s rcode %s answers %u\n", net_dns_type_name(r->dns_type),
                 net_dns_rcode_name(r->dns.rcode), (unsigned)r->dns.answer_count);
            for (uint8_t i = 0u; i < r->dns.answer_count; i++) {
                char val[NET_DNS_MAX_NAME];
                if (net_fmt_dns_value(&r->dns, i, val, sizeof val) != AKN_OK) {
                    return AKN_ERR_INVALID_ARG;
                }
                putf(&o, "answer %s %s %lu\n", net_dns_type_name(r->dns.types[i]), val,
                     (unsigned long)r->dns.ttl[i]);
            }
        }
    }
    if (o.overflow) {
        return AKN_ERR_NO_SPACE;
    }
    *len = o.len;
    return AKN_OK;
}

void net_report_next_name(uint32_t max_seen, char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return;
    }
    uint32_t next = max_seen + 1u;
    (void)snprintf(out, n, "net_%04lu.txt", (unsigned long)next);
}

bool net_report_parse_name(const char *name, uint32_t *number)
{
    if (name == NULL || number == NULL || strncmp(name, "net_", 4u) != 0) {
        return false;
    }
    const char *p = name + 4u;
    uint32_t v = 0u;
    unsigned digits = 0u;
    while (*p >= '0' && *p <= '9') {
        if (digits >= 9u) {
            return false;
        }
        v = v * 10u + (uint32_t)(*p - '0');
        digits++;
        p++;
    }
    if (digits == 0u || strcmp(p, ".txt") != 0) {
        return false;
    }
    *number = v;
    return true;
}
