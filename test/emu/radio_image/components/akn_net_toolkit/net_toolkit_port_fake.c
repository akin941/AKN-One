/*
 * net_toolkit_port_fake.c — test substitute for the station/lwIP/mbedTLS port
 * in components/akn_net_toolkit (TASKS.md AKN-0016/AKN-0017, ADR-0065/
 * ADR-0066). The same API without esp_wifi, esp_netif, lwIP sockets, mbedTLS
 * or a radio: open connects at once to 192.168.1.50/24, ping answers .1 and
 * .5, TCP answers 80/443 open, DNS returns one canned answer, ARP has two
 * entries, HTTP answers one canned 200 and TLS inspect one canned chain.
 * Integration evidence only: it models no RF, sockets, DHCP, TLS or peer.
 * Radio test image only.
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

/* ---- HTTP / TLS fake seam (AKN-0017, ADR-0066) ------------------------------------------ */

akn_err_t akn_net_http_request(const akn_net_http_request_t *req, akn_net_cancel_fn cancel,
                               void *cancel_ctx, akn_net_http_result_t *out)
{
    if (req == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    if (s_state != AKN_NET_STATE_CONNECTED) {
        out->error = NET_HTTP_ERR_NO_CONN;
        return AKN_OK;
    }
    if (cancel != NULL && cancel(cancel_ctx)) {
        out->error = NET_HTTP_ERR_STOPPED;
        printf("emu-net: http stopped\n");
        return AKN_OK;
    }
    out->error = NET_HTTP_ERR_NONE;
    out->response.status = 200u;
    (void)snprintf(out->response.reason, sizeof out->response.reason, "OK");
    out->response.header_count = 2u;
    (void)snprintf(out->response.headers[0], sizeof out->response.headers[0],
                   "Content-Type: text/plain");
    (void)snprintf(out->response.headers[1], sizeof out->response.headers[1],
                   "Content-Length: 5");
    out->response.has_content_length = true;
    out->response.content_length = 5u;
    out->response.body_complete = true;
    out->response.body_bytes = 5u;
    out->response.body_len = 5u;
    memcpy(out->response.body, "hello", 5u);
    printf("emu-net: http method=%s tls=%u status=200\n",
           req->method == NET_HTTP_METHOD_HEAD ? "HEAD" : "GET", req->tls ? 1u : 0u);
    return AKN_OK;
}

akn_err_t akn_net_tls_inspect(const akn_net_tls_request_t *req, akn_net_cancel_fn cancel,
                              void *cancel_ctx, akn_net_tls_result_t *out)
{
    if (req == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    if (s_state != AKN_NET_STATE_CONNECTED) {
        out->error = NET_HTTP_ERR_NO_CONN;
        return AKN_OK;
    }
    if (cancel != NULL && cancel(cancel_ctx)) {
        out->error = NET_HTTP_ERR_STOPPED;
        printf("emu-net: tls stopped\n");
        return AKN_OK;
    }
    out->error = NET_HTTP_ERR_NONE;
    out->info.verify_skipped = true;
    (void)snprintf(out->info.leaf.subject_cn, sizeof out->info.leaf.subject_cn, "example.com");
    (void)snprintf(out->info.leaf.issuer_cn, sizeof out->info.leaf.issuer_cn, "Example CA");
    out->info.leaf.not_before =
        (net_tls_time_t){.present = true, .year = 2020, .mon = 1, .day = 1,
                         .hour = 0, .min = 0, .sec = 0};
    out->info.leaf.not_after =
        (net_tls_time_t){.present = true, .year = 2090, .mon = 1, .day = 1,
                         .hour = 0, .min = 0, .sec = 0};
    out->info.leaf.san_count = 1u;
    (void)snprintf(out->info.leaf.san_dns[0], sizeof out->info.leaf.san_dns[0],
                   "example.com");
    out->info.leaf.key_type = NET_TLS_KEY_RSA;
    out->info.leaf.key_bits = 2048u;
    out->info.chain_count = 1u;
    (void)snprintf(out->info.chain[0].subject_cn, sizeof out->info.chain[0].subject_cn,
                   "Example CA");
    printf("emu-net: tls chain=2 verify=inspection\n");
    return AKN_OK;
}
