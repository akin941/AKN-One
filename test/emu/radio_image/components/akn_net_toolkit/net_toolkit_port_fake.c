/*
 * net_toolkit_port_fake.c — test substitute for the station/lwIP port in
 * components/akn_net_toolkit (TASKS.md AKN-0016, ADR-0065). The same API
 * without esp_wifi, esp_netif, lwIP sockets or a radio: open connects at
 * once to 192.168.1.50/24, ping answers .1 and .5, TCP answers 80/443 open,
 * DNS returns one canned answer, ARP has two entries. Integration evidence
 * only: it models no RF, sockets, DHCP or peer. Radio test image only.
 */
#include "akn_net_toolkit_port.h"

#include <stdio.h>
#include <string.h>

#include "net_conn.h"
#include "net_dns_codec.h"
#include "net_subnet.h"

static bool s_open;
static akn_net_state_t s_state;
static akn_net_ip_info_t s_info;
static uint32_t s_opens;
static uint32_t s_closes;
static uint32_t s_pings;
static uint32_t s_tcp;

akn_err_t akn_net_open(const char *ssid, const char *password)
{
    if (ssid == NULL || password == NULL ||
        net_conn_validate_ssid(ssid, strlen(ssid)) != AKN_OK ||
        net_conn_validate_password(password) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        return AKN_ERR_STATE;
    }
    s_open = true;
    s_opens++;
    s_state = AKN_NET_STATE_CONNECTED;
    s_info = (akn_net_ip_info_t){
        .ip = 0xC0A80132u,
        .prefix = 24u,
        .gateway = 0xC0A80101u,
        .dns = 0xC0A80101u,
    };
    printf("emu-net: open connected\n");
    return AKN_OK;
}

void akn_net_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
    s_state = AKN_NET_STATE_IDLE;
    memset(&s_info, 0, sizeof s_info);
    printf("emu-net: close opens=%lu closes=%lu\n", (unsigned long)s_opens,
           (unsigned long)s_closes);
}

akn_net_state_t akn_net_state(void)
{
    return s_state;
}

akn_net_error_t akn_net_error(void)
{
    return AKN_NET_ERR_NONE;
}

akn_err_t akn_net_ip_info(akn_net_ip_info_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_NET_STATE_CONNECTED) {
        return AKN_ERR_STATE;
    }
    *out = s_info;
    return AKN_OK;
}

akn_err_t akn_net_ip(char *out, size_t n)
{
    if (s_state != AKN_NET_STATE_CONNECTED) {
        return AKN_ERR_STATE;
    }
    return net_ipv4_format(s_info.ip, out, n);
}

akn_err_t akn_net_ping(uint32_t ip, uint32_t timeout_ms, uint32_t *rtt_us)
{
    (void)timeout_ms;
    if (rtt_us == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_NET_STATE_CONNECTED) {
        return AKN_ERR_STATE;
    }
    s_pings++;
    if (ip == 0xC0A80101u) {
        *rtt_us = 12000u;
        return AKN_OK;
    }
    if (ip == 0xC0A80105u) {
        *rtt_us = 500u;
        return AKN_OK;
    }
    return AKN_ERR_TIMEOUT;
}

akn_err_t akn_net_arp_table(akn_net_arp_entry_t *out, size_t max, size_t *count)
{
    if (out == NULL || count == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *count = 0u;
    if (s_state != AKN_NET_STATE_CONNECTED) {
        return AKN_ERR_STATE;
    }
    static const akn_net_arp_entry_t k_arp[2] = {
        {.ip = 0xC0A80101u, .mac = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55}},
        {.ip = 0xC0A80105u, .mac = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0xFF}},
    };
    size_t n = max < 2u ? max : 2u;
    if (n > 0u) {
        memcpy(out, k_arp, n * sizeof k_arp[0]);
    }
    *count = n;
    return AKN_OK;
}

akn_err_t akn_net_tcp_connect(uint32_t ip, uint16_t port, uint32_t timeout_ms, bool *open)
{
    (void)ip;
    (void)timeout_ms;
    if (open == NULL || port == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    *open = false;
    if (s_state != AKN_NET_STATE_CONNECTED) {
        return AKN_ERR_STATE;
    }
    s_tcp++;
    *open = (port == 80u || port == 443u);
    return AKN_OK;
}

akn_err_t akn_net_dns_lookup(const char *name, net_dns_type_t type, uint32_t timeout_ms,
                             net_dns_response_t *out)
{
    (void)name;
    (void)timeout_ms;
    if (name == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_NET_STATE_CONNECTED) {
        return AKN_ERR_STATE;
    }
    memset(out, 0, sizeof(*out));
    out->rcode = NET_DNS_RCODE_OK;
    out->answer_count = 1u;
    out->types[0] = type;
    out->ttl[0] = 300u;
    if (type == NET_DNS_A) {
        out->data[0].a = 0xC0000207u;
        out->data_len[0] = 4u;
    } else if (type == NET_DNS_AAAA) {
        static const uint8_t k_v6[16] = {0x20, 0x01, 0x0d, 0xb8, 0, 0, 0, 0,
                                         0,    0,    0,    0,    0, 0, 0, 1};
        memcpy(out->data[0].aaaa, k_v6, 16u);
        out->data_len[0] = 16u;
    } else {
        (void)snprintf(out->data[0].ptr, sizeof out->data[0].ptr, "5.1.168.192.in-addr.arpa");
        out->data_len[0] = (uint8_t)strlen(out->data[0].ptr);
    }
    printf("emu-net: dns type=%s answers=1\n", net_dns_type_name(type));
    return AKN_OK;
}

uint32_t akn_net_dns_server(void)
{
    return s_state == AKN_NET_STATE_CONNECTED ? s_info.dns : 0u;
}
