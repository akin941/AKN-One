/*
 * net_fmt.c — pure result formatting for the Network Toolkit (TASKS.md
 * AKN-0016). Host-testable.
 */
#include "net_fmt.h"

#include <stdio.h>
#include "net_subnet.h"

const char *net_service_hint(uint16_t port)
{
    switch (port) {
        case 20:
        case 21:
            return "ftp";
        case 22:
            return "ssh";
        case 23:
            return "telnet";
        case 25:
            return "smtp";
        case 53:
            return "dns";
        case 67:
        case 68:
            return "dhcp";
        case 80:
            return "http";
        case 110:
            return "pop3";
        case 111:
            return "rpcbind";
        case 123:
            return "ntp";
        case 135:
            return "msrpc";
        case 139:
            return "netbios";
        case 143:
            return "imap";
        case 161:
            return "snmp";
        case 389:
            return "ldap";
        case 443:
            return "https";
        case 445:
            return "smb";
        case 465:
            return "smtps";
        case 514:
            return "syslog";
        case 587:
            return "submission";
        case 631:
            return "ipp";
        case 993:
            return "imaps";
        case 995:
            return "pop3s";
        case 1433:
            return "mssql";
        case 1521:
            return "oracle";
        case 2049:
            return "nfs";
        case 3306:
            return "mysql";
        case 3389:
            return "rdp";
        case 5432:
            return "postgres";
        case 5900:
            return "vnc";
        case 6379:
            return "redis";
        case 8080:
            return "http-alt";
        case 8443:
            return "https-alt";
        case 9100:
            return "jetdirect";
        default:
            return "unknown";
    }
}

akn_err_t net_fmt_rtt(uint32_t rtt_us, char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (rtt_us < 1000u) {
        int w = snprintf(out, n, "<1 ms");
        return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
    }
    uint32_t ms = (rtt_us + 500u) / 1000u;
    int w = snprintf(out, n, "%lu ms", (unsigned long)ms);
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_fmt_live_host(uint32_t ip, uint32_t rtt_us, char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    char ipbuf[16];
    char rtt[16];
    akn_err_t e = net_ipv4_format(ip, ipbuf, sizeof ipbuf);
    if (e != AKN_OK) {
        return e;
    }
    e = net_fmt_rtt(rtt_us, rtt, sizeof rtt);
    if (e != AKN_OK) {
        return e;
    }
    int w = snprintf(out, n, "%s  %s", ipbuf, rtt);
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_fmt_open_port(uint32_t ip, uint16_t port, char *out, size_t n)
{
    if (out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    char ipbuf[16];
    akn_err_t e = net_ipv4_format(ip, ipbuf, sizeof ipbuf);
    if (e != AKN_OK) {
        return e;
    }
    int w = snprintf(out, n, "%s:%u %s", ipbuf, (unsigned)port, net_service_hint(port));
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_fmt_arp_entry(uint32_t ip, const uint8_t mac[6], char *out, size_t n)
{
    if (mac == NULL || out == NULL || n == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    char ipbuf[16];
    akn_err_t e = net_ipv4_format(ip, ipbuf, sizeof ipbuf);
    if (e != AKN_OK) {
        return e;
    }
    int w = snprintf(out, n, "%s %02x:%02x:%02x:%02x:%02x:%02x", ipbuf, (unsigned)mac[0],
                     (unsigned)mac[1], (unsigned)mac[2], (unsigned)mac[3], (unsigned)mac[4],
                     (unsigned)mac[5]);
    return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
}

akn_err_t net_fmt_dns_value(const net_dns_response_t *r, size_t index, char *out, size_t n)
{
    if (r == NULL || out == NULL || n == 0u || index >= r->answer_count) {
        return AKN_ERR_INVALID_ARG;
    }
    switch (r->types[index]) {
        case NET_DNS_A:
            return net_ipv4_format(r->data[index].a, out, n);
        case NET_DNS_AAAA: {
            const uint8_t *a = r->data[index].aaaa;
            int w = snprintf(out, n, "%x:%x:%x:%x:%x:%x:%x:%x",
                             (unsigned)(((unsigned)a[0] << 8) | a[1]),
                             (unsigned)(((unsigned)a[2] << 8) | a[3]),
                             (unsigned)(((unsigned)a[4] << 8) | a[5]),
                             (unsigned)(((unsigned)a[6] << 8) | a[7]),
                             (unsigned)(((unsigned)a[8] << 8) | a[9]),
                             (unsigned)(((unsigned)a[10] << 8) | a[11]),
                             (unsigned)(((unsigned)a[12] << 8) | a[13]),
                             (unsigned)(((unsigned)a[14] << 8) | a[15]));
            return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
        }
        case NET_DNS_PTR: {
            int w = snprintf(out, n, "%s", r->data[index].ptr);
            return (w < 0 || (size_t)w >= n) ? AKN_ERR_NO_SPACE : AKN_OK;
        }
    }
    return AKN_ERR_INVALID_ARG;
}
