/*
 * ui_port_net_toolkit.c — host UI test port: the fake akn_net_toolkit port
 * and the nettool_tick stubs (TASKS.md AKN-0016). No radio, no sockets.
 */
#include "ui_port_net_toolkit.h"

#include <stdio.h>
#include <string.h>

#include "net_conn.h"
#include "net_subnet.h"
#include "nettool_tick.h"

#define MAX_LIVE  16
#define MAX_PORTS 16
#define MAX_ARP   16

static bool s_open;
static akn_net_state_t s_state;
static akn_net_error_t s_error;
static akn_err_t s_fail_open;
static akn_net_ip_info_t s_info;
static int s_opens;
static int s_closes;

static uint32_t s_live_ips[MAX_LIVE];
static uint32_t s_live_rtts[MAX_LIVE];
static size_t s_live_count;
static int s_pings;

static akn_net_arp_entry_t s_arp[MAX_ARP];
static size_t s_arp_count;
static akn_err_t s_arp_err;

static uint16_t s_open_ports[MAX_PORTS];
static size_t s_open_port_count;
static bool s_tcp_timeout;
static int s_tcp_scans;

static net_dns_response_t s_dns_resp;
static akn_err_t s_dns_err;
static int s_dns_lookups;
static char s_last_dns_name[NET_DNS_MAX_NAME];
static net_dns_type_t s_last_dns_type;

static akn_net_http_result_t s_http_res;
static akn_err_t s_http_err;
static int s_http_requests;
static net_http_method_t s_last_http_method;
static char s_last_http_host[NET_HTTP_HOST_MAX];
static char s_last_http_path[NET_HTTP_PATH_MAX];
static uint16_t s_last_http_port;
static bool s_last_http_tls;
static bool s_http_stopped;

static akn_net_tls_result_t s_tls_res;
static akn_err_t s_tls_err;
static int s_tls_inspects;
static char s_last_tls_host[NET_HTTP_HOST_MAX];
static uint16_t s_last_tls_port;
static bool s_tls_stopped;

void ui_port_net_toolkit_reset(void)
{
    s_open = false;
    s_state = AKN_NET_STATE_IDLE;
    s_error = AKN_NET_ERR_NONE;
    s_fail_open = AKN_OK;
    memset(&s_info, 0, sizeof s_info);
    s_opens = 0;
    s_closes = 0;
    s_live_count = 0u;
    s_pings = 0;
    s_arp_count = 0u;
    s_arp_err = AKN_OK;
    s_open_port_count = 0u;
    s_tcp_timeout = false;
    s_tcp_scans = 0;
    memset(&s_dns_resp, 0, sizeof s_dns_resp);
    s_dns_err = AKN_OK;
    s_dns_lookups = 0;
    s_last_dns_name[0] = '\0';
    s_last_dns_type = NET_DNS_A;
    memset(&s_http_res, 0, sizeof s_http_res);
    s_http_err = AKN_OK;
    s_http_requests = 0;
    s_last_http_method = NET_HTTP_METHOD_GET;
    s_last_http_host[0] = '\0';
    s_last_http_path[0] = '\0';
    s_last_http_port = 0u;
    s_last_http_tls = false;
    s_http_stopped = false;
    memset(&s_tls_res, 0, sizeof s_tls_res);
    s_tls_err = AKN_OK;
    s_tls_inspects = 0;
    s_last_tls_host[0] = '\0';
    s_last_tls_port = 0u;
    s_tls_stopped = false;
}

void ui_port_net_toolkit_fail_open(akn_err_t err)
{
    s_fail_open = err;
}

void ui_port_net_toolkit_complete_connect(uint32_t ip, uint8_t prefix, uint32_t gateway)
{
    s_info.ip = ip;
    s_info.prefix = prefix;
    s_info.gateway = gateway;
    s_info.dns = 0xC0A80101u;
    s_state = AKN_NET_STATE_CONNECTED;
    s_error = AKN_NET_ERR_NONE;
}

void ui_port_net_toolkit_fail_connect(akn_net_error_t err)
{
    s_state = AKN_NET_STATE_FAILED;
    s_error = err;
}

void ui_port_net_toolkit_remote_disconnect(void)
{
    s_state = AKN_NET_STATE_DISCONNECTED;
    s_error = AKN_NET_ERR_NONE;
}

int ui_port_net_toolkit_opens(void)
{
    return s_opens;
}

int ui_port_net_toolkit_closes(void)
{
    return s_closes;
}

bool ui_port_net_toolkit_is_open(void)
{
    return s_open;
}

akn_net_state_t ui_port_net_toolkit_state(void)
{
    return s_state;
}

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
    if (s_fail_open != AKN_OK) {
        akn_err_t e = s_fail_open;
        s_fail_open = AKN_OK;
        return e;
    }
    s_open = true;
    s_opens++;
    s_state = AKN_NET_STATE_CONNECTING;
    s_error = AKN_NET_ERR_NONE;
    memset(&s_info, 0, sizeof s_info);
    return AKN_OK;
}

void akn_net_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
    s_state = AKN_NET_STATE_IDLE;
    s_error = AKN_NET_ERR_NONE;
    memset(&s_info, 0, sizeof s_info);
}

akn_net_state_t akn_net_state(void)
{
    return s_state;
}

akn_net_error_t akn_net_error(void)
{
    return s_error;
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
    akn_net_ip_info_t info;
    if (akn_net_ip_info(&info) != AKN_OK) {
        return AKN_ERR_STATE;
    }
    return net_ipv4_format(info.ip, out, n);
}

void ui_port_net_toolkit_set_live(const uint32_t *ips, const uint32_t *rtt_us, size_t n)
{
    if (n > MAX_LIVE) {
        n = MAX_LIVE;
    }
    s_live_count = n;
    for (size_t i = 0u; i < n; i++) {
        s_live_ips[i] = ips[i];
        s_live_rtts[i] = rtt_us[i];
    }
}

int ui_port_net_toolkit_pings(void)
{
    return s_pings;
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
    for (size_t i = 0u; i < s_live_count; i++) {
        if (s_live_ips[i] == ip) {
            *rtt_us = s_live_rtts[i];
            return AKN_OK;
        }
    }
    return AKN_ERR_TIMEOUT;
}

void ui_port_net_toolkit_set_arp(const akn_net_arp_entry_t *entries, size_t n)
{
    if (n > MAX_ARP) {
        n = MAX_ARP;
    }
    s_arp_count = n;
    if (n > 0u && entries != NULL) {
        memcpy(s_arp, entries, n * sizeof s_arp[0]);
    }
}

void ui_port_net_toolkit_set_arp_err(akn_err_t err)
{
    s_arp_err = err;
}

akn_err_t akn_net_arp_table(akn_net_arp_entry_t *out, size_t max, size_t *count)
{
    if (out == NULL || count == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *count = 0u;
    if (s_arp_err != AKN_OK) {
        return s_arp_err;
    }
    if (s_state != AKN_NET_STATE_CONNECTED) {
        return AKN_ERR_STATE;
    }
    size_t n = s_arp_count < max ? s_arp_count : max;
    if (n > 0u) {
        memcpy(out, s_arp, n * sizeof s_arp[0]);
    }
    *count = n;
    return AKN_OK;
}

void ui_port_net_toolkit_set_open_ports(const uint16_t *ports, size_t n)
{
    if (n > MAX_PORTS) {
        n = MAX_PORTS;
    }
    s_open_port_count = n;
    if (n > 0u && ports != NULL) {
        memcpy(s_open_ports, ports, n * sizeof s_open_ports[0]);
    }
}

void ui_port_net_toolkit_set_tcp_timeout(bool on)
{
    s_tcp_timeout = on;
}

int ui_port_net_toolkit_tcp_scans(void)
{
    return s_tcp_scans;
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
    s_tcp_scans++;
    for (size_t i = 0u; i < s_open_port_count; i++) {
        if (s_open_ports[i] == port) {
            *open = true;
            return AKN_OK;
        }
    }
    if (s_tcp_timeout) {
        return AKN_ERR_TIMEOUT;
    }
    return AKN_OK;
}

void ui_port_net_toolkit_set_dns(const net_dns_response_t *resp, akn_err_t err)
{
    s_dns_err = err;
    if (resp != NULL) {
        s_dns_resp = *resp;
    } else {
        memset(&s_dns_resp, 0, sizeof s_dns_resp);
    }
}

int ui_port_net_toolkit_dns_lookups(void)
{
    return s_dns_lookups;
}

const char *ui_port_net_toolkit_last_dns_name(void)
{
    return s_last_dns_name;
}

net_dns_type_t ui_port_net_toolkit_last_dns_type(void)
{
    return s_last_dns_type;
}

akn_err_t akn_net_dns_lookup(const char *name, net_dns_type_t type, uint32_t timeout_ms,
                             net_dns_response_t *out)
{
    (void)timeout_ms;
    if (name == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_state != AKN_NET_STATE_CONNECTED) {
        return AKN_ERR_STATE;
    }
    s_dns_lookups++;
    (void)snprintf(s_last_dns_name, sizeof s_last_dns_name, "%s", name);
    s_last_dns_type = type;
    if (s_dns_err != AKN_OK) {
        return s_dns_err;
    }
    *out = s_dns_resp;
    return AKN_OK;
}

uint32_t akn_net_dns_server(void)
{
    return s_state == AKN_NET_STATE_CONNECTED ? s_info.dns : 0u;
}

void ui_port_net_toolkit_set_http(const akn_net_http_result_t *res, akn_err_t err)
{
    s_http_err = err;
    if (res != NULL) {
        s_http_res = *res;
    } else {
        memset(&s_http_res, 0, sizeof s_http_res);
    }
}

int ui_port_net_toolkit_http_requests(void)
{
    return s_http_requests;
}

net_http_method_t ui_port_net_toolkit_last_http_method(void)
{
    return s_last_http_method;
}

const char *ui_port_net_toolkit_last_http_host(void)
{
    return s_last_http_host;
}

const char *ui_port_net_toolkit_last_http_path(void)
{
    return s_last_http_path;
}

uint16_t ui_port_net_toolkit_last_http_port(void)
{
    return s_last_http_port;
}

bool ui_port_net_toolkit_last_http_tls(void)
{
    return s_last_http_tls;
}

bool ui_port_net_toolkit_http_stopped(void)
{
    return s_http_stopped;
}

akn_err_t akn_net_http_request(const akn_net_http_request_t *req, akn_net_cancel_fn cancel,
                               void *cancel_ctx, akn_net_http_result_t *out)
{
    if (req == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    s_http_requests++;
    s_last_http_method = req->method;
    (void)snprintf(s_last_http_host, sizeof s_last_http_host, "%s", req->host);
    (void)snprintf(s_last_http_path, sizeof s_last_http_path, "%s", req->path);
    s_last_http_port = req->port;
    s_last_http_tls = req->tls;
    s_http_stopped = false;
    if (s_state != AKN_NET_STATE_CONNECTED) {
        out->error = NET_HTTP_ERR_NO_CONN;
        return AKN_OK;
    }
    if (cancel != NULL && cancel(cancel_ctx)) {
        s_http_stopped = true;
        out->error = NET_HTTP_ERR_STOPPED;
        return AKN_OK;
    }
    if (s_http_err != AKN_OK) {
        out->error = NET_HTTP_ERR_IO;
        return s_http_err;
    }
    *out = s_http_res;
    return AKN_OK;
}

void ui_port_net_toolkit_set_tls(const akn_net_tls_result_t *res, akn_err_t err)
{
    s_tls_err = err;
    if (res != NULL) {
        s_tls_res = *res;
    } else {
        memset(&s_tls_res, 0, sizeof s_tls_res);
    }
}

int ui_port_net_toolkit_tls_inspects(void)
{
    return s_tls_inspects;
}

const char *ui_port_net_toolkit_last_tls_host(void)
{
    return s_last_tls_host;
}

uint16_t ui_port_net_toolkit_last_tls_port(void)
{
    return s_last_tls_port;
}

bool ui_port_net_toolkit_tls_stopped(void)
{
    return s_tls_stopped;
}

akn_err_t akn_net_tls_inspect(const akn_net_tls_request_t *req, akn_net_cancel_fn cancel,
                              void *cancel_ctx, akn_net_tls_result_t *out)
{
    if (req == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    s_tls_inspects++;
    (void)snprintf(s_last_tls_host, sizeof s_last_tls_host, "%s", req->host);
    s_last_tls_port = req->port;
    s_tls_stopped = false;
    if (s_state != AKN_NET_STATE_CONNECTED) {
        out->error = NET_HTTP_ERR_NO_CONN;
        return AKN_OK;
    }
    if (cancel != NULL && cancel(cancel_ctx)) {
        s_tls_stopped = true;
        out->error = NET_HTTP_ERR_STOPPED;
        return AKN_OK;
    }
    if (s_tls_err != AKN_OK) {
        out->error = NET_HTTP_ERR_IO;
        return s_tls_err;
    }
    *out = s_tls_res;
    return AKN_OK;
}

/* ---- tick stubs (tests publish AKN_EVT_TICK themselves) ---------------------------------- */

akn_err_t nettool_tick_start(void)
{
    return AKN_OK;
}

void nettool_tick_stop(void)
{
}
