/*
 * net_toolkit_port.c — ESP32-S3 station-mode network port for the Network
 * Toolkit (TASKS.md AKN-0016/AKN-0017, ADR-0065/ADR-0066). Target-only: the
 * only file in akn_net_toolkit that touches esp_wifi, esp_netif, lwIP or
 * mbedTLS. Nothing runs at boot; the app opens the station on an explicit
 * confirmed connect and close() disconnects and brings the radio back to
 * idle. HTTP/HTTPS GET/HEAD and TLS inspection use bounded 100 ms cancellable
 * I/O slices; TLS runs with SNI and verification disabled in inspection
 * posture (no CA chain, no trust-store changes).
 *
 * STA only: WIFI_MODE_STA with one configured network; no AP, no monitor,
 * no raw 802.11 transmit. All probes are bounded (ICMP timeout, TCP connect
 * timeout, DNS UDP/53 bounded by timeout_ms and a short retry/packet count).
 * The pure codecs/math live outside port/ and are host-tested; the DNS
 * transport uses this component's own query builder/response parser.
 */
#include "akn_net_toolkit_port.h"

#include <errno.h>
#include <fcntl.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>

#include "esp_event.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/etharp.h"
#include "lwip/inet.h"
#include "lwip/ip_addr.h"
#include "lwip/opt.h"
#include "lwip/sockets.h"
#include "mbedtls/net_sockets.h"
#include "mbedtls/oid.h"
#include "mbedtls/pk.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509.h"
#include "mbedtls/x509_crt.h"
#include "net_conn.h"
#include "net_http.h"
#include "net_subnet.h"
#include "net_tls_fmt.h"
#include "ping/ping_sock.h"
#include "psa/crypto.h"

static portMUX_TYPE s_mux = portMUX_INITIALIZER_UNLOCKED;
static net_conn_t s_conn;
static esp_netif_t *s_netif;
static esp_event_handler_instance_t s_wifi_ev;
static esp_event_handler_instance_t s_ip_ev;
static bool s_wifi_inited;
static bool s_wifi_started;
static bool s_handlers;
static uint32_t s_ip;
static uint32_t s_gw;
static uint32_t s_dns;
static uint8_t s_prefix;
static atomic_bool s_accept_events;

static akn_net_state_t map_state(net_conn_state_t st)
{
    switch (st) {
        case NET_CONN_IDLE:
            return AKN_NET_STATE_IDLE;
        case NET_CONN_CONNECTING:
            return AKN_NET_STATE_CONNECTING;
        case NET_CONN_CONNECTED:
            return AKN_NET_STATE_CONNECTED;
        case NET_CONN_FAILED:
            return AKN_NET_STATE_FAILED;
        case NET_CONN_DISCONNECTED:
            return AKN_NET_STATE_DISCONNECTED;
    }
    return AKN_NET_STATE_IDLE;
}

static akn_net_error_t map_error(net_conn_error_t err)
{
    switch (err) {
        case NET_CONN_ERR_NONE:
            return AKN_NET_ERR_NONE;
        case NET_CONN_ERR_WRONG_PASSWORD:
            return AKN_NET_ERR_WRONG_PASSWORD;
        case NET_CONN_ERR_NO_AP:
            return AKN_NET_ERR_NO_AP;
        case NET_CONN_ERR_TIMEOUT:
            return AKN_NET_ERR_TIMEOUT;
        case NET_CONN_ERR_FAILED:
            return AKN_NET_ERR_FAILED;
    }
    return AKN_NET_ERR_FAILED;
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (!atomic_load(&s_accept_events)) {
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        (void)esp_wifi_connect();
        return;
    }
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        const wifi_event_sta_disconnected_t *d = data;
        int reason = d != NULL ? (int)d->reason : 0;
        portENTER_CRITICAL(&s_mux);
        net_conn_on_disconnected(&s_conn, (uint64_t)esp_timer_get_time(), reason);
        portEXIT_CRITICAL(&s_mux);
        return;
    }
    if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        const ip_event_got_ip_t *ev = data;
        if (ev == NULL) {
            return;
        }
        uint32_t ip = (uint32_t)ntohl(ev->ip_info.ip.addr);
        uint32_t mask = (uint32_t)ntohl(ev->ip_info.netmask.addr);
        uint32_t gw = (uint32_t)ntohl(ev->ip_info.gw.addr);
        uint8_t prefix = net_prefix_from_mask(mask);
        uint32_t dns = 0u;
        esp_netif_dns_info_t dinfo;
        memset(&dinfo, 0, sizeof dinfo);
        if (s_netif != NULL &&
            esp_netif_get_dns_info(s_netif, ESP_NETIF_DNS_MAIN, &dinfo) == ESP_OK) {
            dns = (uint32_t)ntohl(dinfo.ip.u_addr.ip4.addr);
        }
        portENTER_CRITICAL(&s_mux);
        s_ip = ip;
        s_prefix = prefix;
        s_gw = gw;
        s_dns = dns;
        net_conn_on_connected(&s_conn, (uint64_t)esp_timer_get_time());
        portEXIT_CRITICAL(&s_mux);
    }
}

static void radio_down(void)
{
    atomic_store(&s_accept_events, false);
    if (s_handlers) {
        (void)esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_ev);
        (void)esp_event_handler_instance_unregister(IP_EVENT, IP_EVENT_STA_GOT_IP, s_ip_ev);
        s_handlers = false;
    }
    if (s_wifi_inited) {
        (void)esp_wifi_disconnect();
    }
    if (s_wifi_started) {
        (void)esp_wifi_stop();
    }
    if (s_wifi_inited) {
        (void)esp_wifi_deinit();
    }
    if (s_netif != NULL) {
        esp_netif_destroy_default_wifi(s_netif);
        s_netif = NULL;
    }
    s_wifi_inited = false;
    s_wifi_started = false;
    portENTER_CRITICAL(&s_mux);
    net_conn_init(&s_conn, NET_CONN_TIMEOUT_MS);
    s_ip = 0u;
    s_prefix = 0u;
    s_gw = 0u;
    s_dns = 0u;
    portEXIT_CRITICAL(&s_mux);
}

akn_err_t akn_net_open(const char *ssid, const char *password)
{
    if (ssid == NULL || password == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t slen = strlen(ssid);
    if (net_conn_validate_ssid(ssid, slen) != AKN_OK ||
        net_conn_validate_password(password) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_wifi_inited) {
        return AKN_ERR_STATE;
    }

    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return AKN_ERR_IO;
    }
    e = esp_netif_init();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return AKN_ERR_IO;
    }
    s_netif = esp_netif_create_default_wifi_sta();
    if (s_netif == NULL) {
        return AKN_ERR_IO;
    }

    e = esp_event_handler_instance_register(WIFI_EVENT, ESP_EVENT_ANY_ID, wifi_event_handler,
                                            NULL, &s_wifi_ev);
    if (e != ESP_OK) {
        esp_netif_destroy_default_wifi(s_netif);
        s_netif = NULL;
        return AKN_ERR_IO;
    }
    e = esp_event_handler_instance_register(IP_EVENT, IP_EVENT_STA_GOT_IP, wifi_event_handler,
                                            NULL, &s_ip_ev);
    if (e != ESP_OK) {
        (void)esp_event_handler_instance_unregister(WIFI_EVENT, ESP_EVENT_ANY_ID, s_wifi_ev);
        esp_netif_destroy_default_wifi(s_netif);
        s_netif = NULL;
        return AKN_ERR_IO;
    }
    s_handlers = true;

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    e = esp_wifi_init(&cfg);
    if (e != ESP_OK) {
        radio_down();
        return AKN_ERR_IO;
    }
    s_wifi_inited = true;
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    e = esp_wifi_set_mode(WIFI_MODE_STA);
    if (e != ESP_OK) {
        radio_down();
        return AKN_ERR_IO;
    }
    wifi_config_t wc;
    memset(&wc, 0, sizeof wc);
    memcpy(wc.sta.ssid, ssid, slen);
    size_t plen = strlen(password);
    if (plen > 0u) {
        memcpy(wc.sta.password, password, plen);
    }
    wc.sta.threshold.authmode = WIFI_AUTH_OPEN;
    wc.sta.pmf_cfg.capable = true;
    wc.sta.pmf_cfg.required = false;
    e = esp_wifi_set_config(WIFI_IF_STA, &wc);
    if (e != ESP_OK) {
        radio_down();
        return AKN_ERR_IO;
    }
    portENTER_CRITICAL(&s_mux);
    net_conn_init(&s_conn, NET_CONN_TIMEOUT_MS);
    (void)net_conn_begin(&s_conn, (uint64_t)esp_timer_get_time());
    s_ip = 0u;
    s_prefix = 0u;
    s_gw = 0u;
    s_dns = 0u;
    portEXIT_CRITICAL(&s_mux);
    atomic_store(&s_accept_events, true);

    e = esp_wifi_start();
    if (e != ESP_OK) {
        radio_down();
        return AKN_ERR_IO;
    }
    s_wifi_started = true;
    return AKN_OK;
}

void akn_net_close(void)
{
    radio_down();
}

akn_net_state_t akn_net_state(void)
{
    net_conn_state_t st;
    portENTER_CRITICAL(&s_mux);
    st = net_conn_tick(&s_conn, (uint64_t)esp_timer_get_time());
    portEXIT_CRITICAL(&s_mux);
    return map_state(st);
}

akn_net_error_t akn_net_error(void)
{
    net_conn_error_t err;
    portENTER_CRITICAL(&s_mux);
    (void)net_conn_tick(&s_conn, (uint64_t)esp_timer_get_time());
    err = s_conn.error;
    portEXIT_CRITICAL(&s_mux);
    return map_error(err);
}

akn_err_t akn_net_ip_info(akn_net_ip_info_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    portENTER_CRITICAL(&s_mux);
    net_conn_state_t st = net_conn_tick(&s_conn, (uint64_t)esp_timer_get_time());
    if (st != NET_CONN_CONNECTED) {
        portEXIT_CRITICAL(&s_mux);
        return AKN_ERR_STATE;
    }
    out->ip = s_ip;
    out->prefix = s_prefix;
    out->gateway = s_gw;
    out->dns = s_dns;
    portEXIT_CRITICAL(&s_mux);
    return AKN_OK;
}

akn_err_t akn_net_ip(char *out, size_t n)
{
    akn_net_ip_info_t info;
    AKN_CHECK_RET(akn_net_ip_info(&info));
    return net_ipv4_format(info.ip, out, n);
}

static bool connected_now(void)
{
    return akn_net_state() == AKN_NET_STATE_CONNECTED;
}

typedef struct {
    SemaphoreHandle_t done;
    bool success;
} ping_wait_t;

static void ping_on_success(esp_ping_handle_t hdl, void *args)
{
    (void)hdl;
    ping_wait_t *w = args;
    w->success = true;
    (void)xSemaphoreGive(w->done);
}

static void ping_on_timeout(esp_ping_handle_t hdl, void *args)
{
    (void)hdl;
    ping_wait_t *w = args;
    (void)xSemaphoreGive(w->done);
}

static void ping_on_end(esp_ping_handle_t hdl, void *args)
{
    (void)hdl;
    ping_wait_t *w = args;
    (void)xSemaphoreGive(w->done);
}

akn_err_t akn_net_ping(uint32_t ip, uint32_t timeout_ms, uint32_t *rtt_us)
{
    if (rtt_us == NULL || ip == 0u || timeout_ms < 50u || timeout_ms > 5000u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!connected_now()) {
        return AKN_ERR_STATE;
    }
    char ipstr[16];
    AKN_CHECK_RET(net_ipv4_format(ip, ipstr, sizeof ipstr));
    esp_ping_config_t cfg = ESP_PING_DEFAULT_CONFIG();
    cfg.count = 1u;
    cfg.interval_ms = 100u;
    cfg.timeout_ms = timeout_ms;
    cfg.data_size = 32u;
    ip_addr_t target;
    memset(&target, 0, sizeof target);
    if (ipaddr_aton(ipstr, &target) == 0) {
        return AKN_ERR_INVALID_ARG;
    }
    cfg.target_addr = target;

    SemaphoreHandle_t done = xSemaphoreCreateBinary();
    if (done == NULL) {
        return AKN_ERR_NO_MEM;
    }
    ping_wait_t wait = {.done = done, .success = false};
    esp_ping_callbacks_t cbs;
    memset(&cbs, 0, sizeof cbs);
    cbs.cb_args = &wait;
    cbs.on_ping_success = ping_on_success;
    cbs.on_ping_timeout = ping_on_timeout;
    cbs.on_ping_end = ping_on_end;
    esp_ping_handle_t hdl = NULL;
    esp_err_t e = esp_ping_new_session(&cfg, &cbs, &hdl);
    if (e != ESP_OK || hdl == NULL) {
        vSemaphoreDelete(done);
        return AKN_ERR_IO;
    }
    e = esp_ping_start(hdl);
    if (e != ESP_OK) {
        (void)esp_ping_delete_session(hdl);
        vSemaphoreDelete(done);
        return AKN_ERR_IO;
    }
    TickType_t ticks = pdMS_TO_TICKS(timeout_ms + 500u);
    bool signaled = xSemaphoreTake(done, ticks) == pdTRUE;
    uint32_t elapsed_ms = 0u;
    if (signaled && wait.success) {
        (void)esp_ping_get_profile(hdl, ESP_PING_PROF_TIMEGAP, &elapsed_ms, sizeof elapsed_ms);
    }
    (void)esp_ping_stop(hdl);
    (void)esp_ping_delete_session(hdl);
    vSemaphoreDelete(done);
    if (!signaled || !wait.success) {
        return AKN_ERR_TIMEOUT;
    }
    *rtt_us = elapsed_ms * 1000u;
    return AKN_OK;
}

akn_err_t akn_net_arp_table(akn_net_arp_entry_t *out, size_t max, size_t *count)
{
    if (out == NULL || count == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *count = 0u;
    if (!connected_now()) {
        return AKN_ERR_STATE;
    }
    size_t n = 0u;
    for (size_t i = 0u; i < (size_t)ARP_TABLE_SIZE && n < max; i++) {
        ip4_addr_t *ipaddr = NULL;
        struct netif *netif = NULL;
        struct eth_addr *eth = NULL;
        if (etharp_get_entry(i, &ipaddr, &netif, &eth) != 1 || ipaddr == NULL || eth == NULL) {
            continue;
        }
        out[n].ip = (uint32_t)ntohl(ipaddr->addr);
        memcpy(out[n].mac, eth->addr, 6u);
        n++;
    }
    *count = n;
    return AKN_OK;
}

akn_err_t akn_net_tcp_connect(uint32_t ip, uint16_t port, uint32_t timeout_ms, bool *open)
{
    if (open == NULL || ip == 0u || port == 0u || timeout_ms < 50u || timeout_ms > 2000u) {
        return AKN_ERR_INVALID_ARG;
    }
    *open = false;
    if (!connected_now()) {
        return AKN_ERR_STATE;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return AKN_ERR_IO;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return AKN_ERR_IO;
    }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = htonl(ip);
    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc == 0) {
        close(fd);
        *open = true;
        return AKN_OK;
    }
    if (errno != EINPROGRESS) {
        close(fd);
        return AKN_OK; /* refused/closed */
    }
    fd_set wfds;
    FD_ZERO(&wfds);
    FD_SET(fd, &wfds);
    struct timeval tv;
    tv.tv_sec = (long)(timeout_ms / 1000u);
    tv.tv_usec = (long)((timeout_ms % 1000u) * 1000u);
    int ready = select(fd + 1, NULL, &wfds, NULL, &tv);
    if (ready == 0) {
        close(fd);
        return AKN_ERR_TIMEOUT;
    }
    if (ready < 0) {
        close(fd);
        return AKN_ERR_IO;
    }
    int soerr = 0;
    socklen_t slen = sizeof soerr;
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen) != 0) {
        close(fd);
        return AKN_ERR_IO;
    }
    close(fd);
    *open = (soerr == 0);
    return AKN_OK;
}

uint32_t akn_net_dns_server(void)
{
    uint32_t dns;
    portENTER_CRITICAL(&s_mux);
    dns = s_dns;
    portEXIT_CRITICAL(&s_mux);
    return dns;
}

akn_err_t akn_net_dns_lookup(const char *name, net_dns_type_t type, uint32_t timeout_ms,
                             net_dns_response_t *out)
{
    if (name == NULL || out == NULL || timeout_ms < 100u || timeout_ms > 10000u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!connected_now()) {
        return AKN_ERR_STATE;
    }
    uint32_t server = akn_net_dns_server();
    if (server == 0u) {
        return AKN_ERR_STATE;
    }
    uint8_t query[NET_DNS_MAX_MSG];
    size_t qlen = 0u;
    uint16_t id = (uint16_t)((uint64_t)esp_timer_get_time() & 0xFFFFu);
    if (id == 0u) {
        id = 1u;
    }
    AKN_CHECK_RET(net_dns_build_query(name, type, id, query, sizeof query, &qlen));

    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) {
        return AKN_ERR_IO;
    }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(53u);
    sa.sin_addr.s_addr = htonl(server);
    if (sendto(fd, query, qlen, 0, (struct sockaddr *)&sa, sizeof sa) < 0) {
        close(fd);
        return AKN_ERR_IO;
    }
    uint64_t deadline = (uint64_t)esp_timer_get_time() + (uint64_t)timeout_ms * 1000u;
    akn_err_t result = AKN_ERR_TIMEOUT;
    uint8_t resp[NET_DNS_MAX_MSG];
    for (unsigned attempt = 0u; attempt < 8u; attempt++) {
        uint64_t now = (uint64_t)esp_timer_get_time();
        if (now >= deadline) {
            break;
        }
        uint32_t rem_ms = (uint32_t)((deadline - now + 999u) / 1000u);
        if (rem_ms == 0u) {
            rem_ms = 1u;
        }
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(fd, &rfds);
        struct timeval tv;
        tv.tv_sec = (long)(rem_ms / 1000u);
        tv.tv_usec = (long)((rem_ms % 1000u) * 1000u);
        int ready = select(fd + 1, &rfds, NULL, NULL, &tv);
        if (ready <= 0) {
            continue;
        }
        struct sockaddr_in from;
        socklen_t flen = sizeof from;
        ssize_t n = recvfrom(fd, resp, sizeof resp, 0, (struct sockaddr *)&from, &flen);
        if (n <= 0) {
            continue;
        }
        akn_err_t pe = net_dns_parse_response(resp, (size_t)n, id, out);
        if (pe == AKN_OK) {
            result = AKN_OK;
            break;
        }
    }
    close(fd);
    return result;
}

/* ---- HTTP client and TLS certificate inspection (AKN-0017, ADR-0066) ------------------- */

typedef struct {
    int fd;
    uint64_t deadline_us;
    akn_net_cancel_fn cancel;
    void *cancel_ctx;
    net_http_error_t err;
} tls_io_t;

typedef struct {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    tls_io_t io;
} tls_session_t;

typedef struct {
    bool tls;
    int fd;
    tls_session_t *sess;
    uint64_t deadline_us;
    akn_net_cancel_fn cancel;
    void *cancel_ctx;
} net_stream_t;

static uint64_t net_now_us(void)
{
    return (uint64_t)esp_timer_get_time();
}

static bool net_cancelled(akn_net_cancel_fn cancel, void *ctx)
{
    return cancel != NULL && cancel(ctx);
}

/* Wait until fd is ready (or cancel/deadline). Returns NONE when ready. */
static net_http_error_t io_wait(int fd, bool want_read, uint64_t deadline_us,
                                akn_net_cancel_fn cancel, void *cancel_ctx)
{
    for (;;) {
        if (net_cancelled(cancel, cancel_ctx)) {
            return NET_HTTP_ERR_STOPPED;
        }
        uint64_t now = net_now_us();
        if (now >= deadline_us) {
            return NET_HTTP_ERR_TIMEOUT;
        }
        uint64_t rem_us = deadline_us - now;
        uint32_t slice_ms = rem_us > 100000ULL ? 100u : (uint32_t)((rem_us + 999ULL) / 1000ULL);
        if (slice_ms == 0u) {
            slice_ms = 1u;
        }
        fd_set set;
        FD_ZERO(&set);
        FD_SET(fd, &set);
        struct timeval tv;
        tv.tv_sec = (long)(slice_ms / 1000u);
        tv.tv_usec = (long)((slice_ms % 1000u) * 1000u);
        int ready;
        if (want_read) {
            ready = select(fd + 1, &set, NULL, NULL, &tv);
        } else {
            ready = select(fd + 1, NULL, &set, NULL, &tv);
        }
        if (ready < 0) {
            if (errno == EINTR) {
                continue;
            }
            return NET_HTTP_ERR_IO;
        }
        if (ready > 0) {
            return NET_HTTP_ERR_NONE;
        }
    }
}

static net_http_error_t resolve_host_ipv4(const char *host, uint32_t *ip,
                                          uint32_t dns_timeout_ms, akn_net_cancel_fn cancel,
                                          void *cancel_ctx)
{
    uint32_t literal = 0u;
    if (net_ipv4_parse(host, &literal) && literal != 0u) {
        *ip = literal;
        return NET_HTTP_ERR_NONE;
    }
    if (net_cancelled(cancel, cancel_ctx)) {
        return NET_HTTP_ERR_STOPPED;
    }
    if (!connected_now()) {
        return NET_HTTP_ERR_NO_CONN;
    }
    net_dns_response_t *resp = calloc(1u, sizeof *resp);
    if (resp == NULL) {
        return NET_HTTP_ERR_IO;
    }
    akn_err_t e = akn_net_dns_lookup(host, NET_DNS_A, dns_timeout_ms, resp);
    net_http_error_t out = NET_HTTP_ERR_NONE;
    if (e == AKN_ERR_TIMEOUT) {
        out = NET_HTTP_ERR_TIMEOUT;
    } else if (e == AKN_ERR_STATE) {
        out = NET_HTTP_ERR_NO_CONN;
    } else if (e != AKN_OK) {
        out = NET_HTTP_ERR_DNS;
    } else {
        out = NET_HTTP_ERR_DNS;
        if (resp->rcode == NET_DNS_RCODE_OK) {
            for (uint8_t i = 0u; i < resp->answer_count; i++) {
                if (resp->types[i] == NET_DNS_A && resp->data[i].a != 0u) {
                    *ip = resp->data[i].a;
                    out = NET_HTTP_ERR_NONE;
                    break;
                }
            }
        }
    }
    free(resp);
    return out;
}

static net_http_error_t tcp_connect_bounded(uint32_t ip, uint16_t port, uint32_t timeout_ms,
                                            akn_net_cancel_fn cancel, void *cancel_ctx,
                                            int *out_fd)
{
    *out_fd = -1;
    if (net_cancelled(cancel, cancel_ctx)) {
        return NET_HTTP_ERR_STOPPED;
    }
    int fd = socket(AF_INET, SOCK_STREAM, 0);
    if (fd < 0) {
        return NET_HTTP_ERR_CONNECT;
    }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        close(fd);
        return NET_HTTP_ERR_CONNECT;
    }
    struct sockaddr_in sa;
    memset(&sa, 0, sizeof sa);
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    sa.sin_addr.s_addr = htonl(ip);
    int rc = connect(fd, (struct sockaddr *)&sa, sizeof sa);
    if (rc == 0) {
        *out_fd = fd;
        return NET_HTTP_ERR_NONE;
    }
    if (errno != EINPROGRESS) {
        close(fd);
        return NET_HTTP_ERR_CONNECT;
    }
    uint64_t deadline = net_now_us() + (uint64_t)timeout_ms * 1000ULL;
    for (;;) {
        net_http_error_t e = io_wait(fd, false, deadline, cancel, cancel_ctx);
        if (e != NET_HTTP_ERR_NONE) {
            close(fd);
            return e == NET_HTTP_ERR_IO ? NET_HTTP_ERR_CONNECT : e;
        }
        int soerr = 0;
        socklen_t slen = sizeof soerr;
        if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &soerr, &slen) != 0) {
            close(fd);
            return NET_HTTP_ERR_CONNECT;
        }
        if (soerr != 0) {
            close(fd);
            return NET_HTTP_ERR_CONNECT;
        }
        *out_fd = fd;
        return NET_HTTP_ERR_NONE;
    }
}

static int tls_send_cb(void *ctx, const unsigned char *buf, size_t len)
{
    tls_io_t *io = ctx;
    if (io->err != NET_HTTP_ERR_NONE) {
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    net_http_error_t e = io_wait(io->fd, false, io->deadline_us, io->cancel, io->cancel_ctx);
    if (e != NET_HTTP_ERR_NONE) {
        io->err = e;
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    ssize_t n = send(io->fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return MBEDTLS_ERR_SSL_WANT_WRITE;
        }
        io->err = NET_HTTP_ERR_IO;
        return MBEDTLS_ERR_NET_SEND_FAILED;
    }
    return (int)n;
}

static int tls_recv_cb(void *ctx, unsigned char *buf, size_t len)
{
    tls_io_t *io = ctx;
    if (io->err != NET_HTTP_ERR_NONE) {
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    net_http_error_t e = io_wait(io->fd, true, io->deadline_us, io->cancel, io->cancel_ctx);
    if (e != NET_HTTP_ERR_NONE) {
        io->err = e;
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    ssize_t n = recv(io->fd, buf, len, 0);
    if (n < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            return MBEDTLS_ERR_SSL_WANT_READ;
        }
        io->err = NET_HTTP_ERR_IO;
        return MBEDTLS_ERR_NET_RECV_FAILED;
    }
    return (int)n;
}

static tls_session_t *tls_session_open(int fd, const char *host, uint64_t deadline_us,
                                       akn_net_cancel_fn cancel, void *cancel_ctx)
{
    tls_session_t *ts = calloc(1u, sizeof *ts);
    if (ts == NULL) {
        return NULL;
    }
    mbedtls_ssl_init(&ts->ssl);
    mbedtls_ssl_config_init(&ts->conf);
    if (psa_crypto_init() != PSA_SUCCESS) {
        goto fail;
    }
    int ret = mbedtls_ssl_config_defaults(&ts->conf, MBEDTLS_SSL_IS_CLIENT,
                                          MBEDTLS_SSL_TRANSPORT_STREAM,
                                          MBEDTLS_SSL_PRESET_DEFAULT);
    if (ret != 0) {
        goto fail;
    }
    /* Inspection posture: no CA chain, no trust store writes, verification
     * skipped; callers must show "verify: not verified (inspection)". */
    mbedtls_ssl_conf_authmode(&ts->conf, MBEDTLS_SSL_VERIFY_NONE);
    ret = mbedtls_ssl_setup(&ts->ssl, &ts->conf);
    if (ret != 0) {
        goto fail;
    }
    ret = mbedtls_ssl_set_hostname(&ts->ssl, host);
    if (ret != 0) {
        goto fail;
    }
    ts->io.fd = fd;
    ts->io.deadline_us = deadline_us;
    ts->io.cancel = cancel;
    ts->io.cancel_ctx = cancel_ctx;
    ts->io.err = NET_HTTP_ERR_NONE;
    mbedtls_ssl_set_bio(&ts->ssl, &ts->io, tls_send_cb, tls_recv_cb, NULL);
    return ts;
fail:
    mbedtls_ssl_free(&ts->ssl);
    mbedtls_ssl_config_free(&ts->conf);
    free(ts);
    return NULL;
}

static void tls_session_close(tls_session_t *ts)
{
    if (ts == NULL) {
        return;
    }
    (void)mbedtls_ssl_close_notify(&ts->ssl);
    mbedtls_ssl_free(&ts->ssl);
    mbedtls_ssl_config_free(&ts->conf);
    free(ts);
}

static net_http_error_t tls_handshake(tls_session_t *ts)
{
    int ret;
    while ((ret = mbedtls_ssl_handshake(&ts->ssl)) != 0) {
        if (ts->io.err != NET_HTTP_ERR_NONE) {
            return ts->io.err;
        }
        if (ret == MBEDTLS_ERR_SSL_WANT_READ || ret == MBEDTLS_ERR_SSL_WANT_WRITE) {
            if (net_cancelled(ts->io.cancel, ts->io.cancel_ctx)) {
                return NET_HTTP_ERR_STOPPED;
            }
            if (net_now_us() >= ts->io.deadline_us) {
                return NET_HTTP_ERR_TIMEOUT;
            }
            continue;
        }
        return NET_HTTP_ERR_TLS;
    }
    return NET_HTTP_ERR_NONE;
}

static net_http_error_t stream_write(net_stream_t *st, const uint8_t *data, size_t len)
{
    if (st->tls) {
        tls_session_t *ts = st->sess;
        size_t off = 0u;
        while (off < len) {
            if (ts->io.err != NET_HTTP_ERR_NONE) {
                return ts->io.err;
            }
            if (net_cancelled(st->cancel, st->cancel_ctx)) {
                return NET_HTTP_ERR_STOPPED;
            }
            if (net_now_us() >= st->deadline_us) {
                return NET_HTTP_ERR_TIMEOUT;
            }
            int w = mbedtls_ssl_write(&ts->ssl, data + off, len - off);
            if (w > 0) {
                off += (size_t)w;
                continue;
            }
            if (w == MBEDTLS_ERR_SSL_WANT_READ || w == MBEDTLS_ERR_SSL_WANT_WRITE) {
                continue;
            }
            return NET_HTTP_ERR_TLS;
        }
        return NET_HTTP_ERR_NONE;
    }
    size_t off = 0u;
    while (off < len) {
        if (net_cancelled(st->cancel, st->cancel_ctx)) {
            return NET_HTTP_ERR_STOPPED;
        }
        if (net_now_us() >= st->deadline_us) {
            return NET_HTTP_ERR_TIMEOUT;
        }
        ssize_t n = send(st->fd, data + off, len - off, 0);
        if (n > 0) {
            off += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            net_http_error_t e =
                io_wait(st->fd, false, st->deadline_us, st->cancel, st->cancel_ctx);
            if (e != NET_HTTP_ERR_NONE) {
                return e;
            }
            continue;
        }
        return NET_HTTP_ERR_IO;
    }
    return NET_HTTP_ERR_NONE;
}

static ssize_t stream_read(net_stream_t *st, uint8_t *buf, size_t cap, net_http_error_t *err)
{
    *err = NET_HTTP_ERR_NONE;
    if (st->tls) {
        tls_session_t *ts = st->sess;
        for (;;) {
            if (ts->io.err != NET_HTTP_ERR_NONE) {
                *err = ts->io.err;
                return -1;
            }
            if (net_cancelled(st->cancel, st->cancel_ctx)) {
                *err = NET_HTTP_ERR_STOPPED;
                return -1;
            }
            if (net_now_us() >= st->deadline_us) {
                *err = NET_HTTP_ERR_TIMEOUT;
                return -1;
            }
            int r = mbedtls_ssl_read(&ts->ssl, buf, cap);
            if (r >= 0) {
                return (ssize_t)r;
            }
            if (r == MBEDTLS_ERR_SSL_WANT_READ || r == MBEDTLS_ERR_SSL_WANT_WRITE) {
                continue;
            }
            *err = NET_HTTP_ERR_TLS;
            return -1;
        }
    }
    for (;;) {
        if (net_cancelled(st->cancel, st->cancel_ctx)) {
            *err = NET_HTTP_ERR_STOPPED;
            return -1;
        }
        if (net_now_us() >= st->deadline_us) {
            *err = NET_HTTP_ERR_TIMEOUT;
            return -1;
        }
        ssize_t n = recv(st->fd, buf, cap, 0);
        if (n >= 0) {
            return n;
        }
        if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
            net_http_error_t e =
                io_wait(st->fd, true, st->deadline_us, st->cancel, st->cancel_ctx);
            if (e != NET_HTTP_ERR_NONE) {
                *err = e;
                return -1;
            }
            continue;
        }
        *err = NET_HTTP_ERR_IO;
        return -1;
    }
}

static bool http_headers_present(const uint8_t *buf, size_t len)
{
    for (size_t i = 0u; i + 3u < len; i++) {
        if (buf[i] == '\r' && buf[i + 1u] == '\n' && buf[i + 2u] == '\r' &&
            buf[i + 3u] == '\n') {
            return true;
        }
    }
    for (size_t i = 0u; i + 1u < len; i++) {
        if (buf[i] == '\n' && buf[i + 1u] == '\n') {
            return true;
        }
    }
    return false;
}

static net_http_error_t read_http_response(net_stream_t *st, bool head_request,
                                           net_http_response_t *out)
{
    uint8_t *buf = malloc(NET_HTTP_RECV_MAX);
    if (buf == NULL) {
        return NET_HTTP_ERR_IO;
    }
    size_t used = 0u;
    bool headers_seen = false;
    bool eof = false;
    for (;;) {
        if (used >= (size_t)NET_HTTP_RECV_MAX) {
            break;
        }
        net_http_error_t rerr = NET_HTTP_ERR_NONE;
        ssize_t n = stream_read(st, buf + used, (size_t)NET_HTTP_RECV_MAX - used, &rerr);
        if (n < 0) {
            free(buf);
            return rerr;
        }
        if (n == 0) {
            eof = true;
            break;
        }
        used += (size_t)n;
        if (!headers_seen) {
            if (!http_headers_present(buf, used)) {
                continue;
            }
            headers_seen = true;
        }
        akn_err_t pe = net_http_parse_response(buf, used, head_request, false, out);
        if (pe != AKN_OK) {
            free(buf);
            return NET_HTTP_ERR_MALFORMED;
        }
        if (head_request || out->body_complete) {
            free(buf);
            return NET_HTTP_ERR_NONE;
        }
    }
    akn_err_t pe = net_http_parse_response(buf, used, head_request, eof, out);
    free(buf);
    return pe == AKN_OK ? NET_HTTP_ERR_NONE : NET_HTTP_ERR_MALFORMED;
}

static void copy_ascii_field(char *dst, size_t cap, const unsigned char *src, size_t len)
{
    if (dst == NULL || cap == 0u) {
        return;
    }
    size_t i = 0u;
    if (src != NULL) {
        while (i + 1u < cap && i < len) {
            unsigned char c = src[i];
            if (c == 0u) {
                break;
            }
            if (c < 0x20u || c > 0x7Eu) {
                c = '?';
            }
            dst[i] = (char)c;
            i++;
        }
    }
    dst[i] = '\0';
}

static void dn_extract(const mbedtls_x509_name *dn, const char *oid, size_t oid_len,
                       char *dst, size_t cap)
{
    for (const mbedtls_x509_name *n = dn; n != NULL; n = n->next) {
        if (n->oid.len == oid_len && n->oid.p != NULL &&
            memcmp(n->oid.p, oid, oid_len) == 0) {
            copy_ascii_field(dst, cap, n->val.p, n->val.len);
            return;
        }
    }
    if (dst != NULL && cap > 0u) {
        dst[0] = '\0';
    }
}

static void time_extract(const mbedtls_x509_time *src, net_tls_time_t *dst)
{
    dst->present = src->year >= 1970 && src->year <= 9999;
    dst->year = src->year;
    dst->mon = src->mon;
    dst->day = src->day;
    dst->hour = src->hour;
    dst->min = src->min;
    dst->sec = src->sec;
}

static void san_extract(const mbedtls_x509_crt *crt, net_tls_cert_t *leaf)
{
    const mbedtls_x509_sequence *cur = &crt->subject_alt_names;
    leaf->san_count = 0u;
    leaf->san_truncated = false;
    for (; cur != NULL; cur = cur->next) {
        if (cur->buf.p == NULL || cur->buf.len == 0u) {
            continue;
        }
        mbedtls_x509_subject_alternative_name san;
        memset(&san, 0, sizeof san);
        int ret = mbedtls_x509_parse_subject_alt_name(&cur->buf, &san);
        if (ret == 0 && san.type == MBEDTLS_X509_SAN_DNS_NAME) {
            const mbedtls_x509_buf *nm = &san.san.unstructured_name;
            if (nm->p != NULL && nm->len > 0u && nm->len < NET_TLS_STR_MAX) {
                if (leaf->san_count < NET_TLS_SAN_MAX) {
                    copy_ascii_field(leaf->san_dns[leaf->san_count], NET_TLS_STR_MAX, nm->p,
                                     nm->len);
                    if (leaf->san_dns[leaf->san_count][0] != '\0') {
                        leaf->san_count++;
                    }
                } else {
                    leaf->san_truncated = true;
                }
            }
        }
        mbedtls_x509_free_subject_alt_name(&san);
    }
}

static void key_extract(const mbedtls_x509_crt *crt, net_tls_cert_t *leaf)
{
    psa_key_type_t kt = mbedtls_pk_get_key_type(&crt->pk);
    if (PSA_KEY_TYPE_IS_RSA(kt)) {
        leaf->key_type = NET_TLS_KEY_RSA;
    } else if (PSA_KEY_TYPE_IS_ECC(kt)) {
        leaf->key_type = NET_TLS_KEY_EC;
    } else {
        leaf->key_type = NET_TLS_KEY_UNKNOWN;
    }
    size_t bits = mbedtls_pk_get_bitlen(&crt->pk);
    leaf->key_bits = bits > 65535u ? 65535u : (uint16_t)bits;
}

static void tls_info_extract(const mbedtls_x509_crt *leaf, net_tls_info_t *info)
{
    net_tls_info_init(info);
    info->verify_skipped = true;
    dn_extract(&leaf->subject, MBEDTLS_OID_AT_CN, sizeof(MBEDTLS_OID_AT_CN) - 1u,
               info->leaf.subject_cn, sizeof info->leaf.subject_cn);
    dn_extract(&leaf->subject, MBEDTLS_OID_AT_ORGANIZATION,
               sizeof(MBEDTLS_OID_AT_ORGANIZATION) - 1u, info->leaf.subject_o,
               sizeof info->leaf.subject_o);
    dn_extract(&leaf->subject, MBEDTLS_OID_AT_ORG_UNIT, sizeof(MBEDTLS_OID_AT_ORG_UNIT) - 1u,
               info->leaf.subject_ou, sizeof info->leaf.subject_ou);
    dn_extract(&leaf->issuer, MBEDTLS_OID_AT_CN, sizeof(MBEDTLS_OID_AT_CN) - 1u,
               info->leaf.issuer_cn, sizeof info->leaf.issuer_cn);
    dn_extract(&leaf->issuer, MBEDTLS_OID_AT_ORGANIZATION,
               sizeof(MBEDTLS_OID_AT_ORGANIZATION) - 1u, info->leaf.issuer_o,
               sizeof info->leaf.issuer_o);
    dn_extract(&leaf->issuer, MBEDTLS_OID_AT_ORG_UNIT, sizeof(MBEDTLS_OID_AT_ORG_UNIT) - 1u,
               info->leaf.issuer_ou, sizeof info->leaf.issuer_ou);
    time_extract(&leaf->valid_from, &info->leaf.not_before);
    time_extract(&leaf->valid_to, &info->leaf.not_after);
    san_extract(leaf, &info->leaf);
    key_extract(leaf, &info->leaf);

    uint8_t n = 0u;
    for (const mbedtls_x509_crt *cur = leaf->next; cur != NULL; cur = cur->next) {
        if (n >= NET_TLS_CHAIN_MAX) {
            info->chain_truncated = true;
            break;
        }
        dn_extract(&cur->subject, MBEDTLS_OID_AT_CN, sizeof(MBEDTLS_OID_AT_CN) - 1u,
                   info->chain[n].subject_cn, sizeof info->chain[n].subject_cn);
        dn_extract(&cur->issuer, MBEDTLS_OID_AT_CN, sizeof(MBEDTLS_OID_AT_CN) - 1u,
                   info->chain[n].issuer_cn, sizeof info->chain[n].issuer_cn);
        info->chain[n].self_issued =
            cur->subject_raw.len == cur->issuer_raw.len && cur->subject_raw.p != NULL &&
            cur->issuer_raw.p != NULL &&
            memcmp(cur->subject_raw.p, cur->issuer_raw.p, cur->subject_raw.len) == 0;
        n++;
    }
    info->chain_count = n;
}

akn_err_t akn_net_http_request(const akn_net_http_request_t *req, akn_net_cancel_fn cancel,
                               void *cancel_ctx, akn_net_http_result_t *out)
{
    if (req == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    out->error = NET_HTTP_ERR_NONE;
    if (req->host[0] == '\0' || req->host[NET_HTTP_HOST_MAX - 1u] != '\0' ||
        req->path[0] != '/' || req->path[NET_HTTP_PATH_MAX - 1u] != '\0' ||
        req->port == 0u || req->connect_timeout_ms < 100u ||
        req->connect_timeout_ms > 15000u || req->read_timeout_ms < 100u ||
        req->read_timeout_ms > 15000u || req->dns_timeout_ms < 100u ||
        req->dns_timeout_ms > 10000u ||
        (req->method != NET_HTTP_METHOD_GET && req->method != NET_HTTP_METHOD_HEAD)) {
        return AKN_ERR_INVALID_ARG;
    }
    uint32_t ignored = 0u;
    if (!net_ipv4_parse(req->host, &ignored)) {
        char hostcheck[NET_HTTP_HOST_MAX];
        uint16_t pcheck = 0u;
        if (strchr(req->host, ':') != NULL ||
            net_http_parse_host_port(req->host, hostcheck, sizeof hostcheck, 443u,
                                     &pcheck) != AKN_OK) {
            return AKN_ERR_INVALID_ARG;
        }
    }
    net_http_request_t hr;
    memset(&hr, 0, sizeof hr);
    hr.tls = req->tls;
    hr.method = req->method;
    hr.port = req->port;
    size_t hlen = strlen(req->host);
    size_t plen = strlen(req->path);
    if (hlen >= sizeof hr.host || plen >= sizeof hr.path) {
        return AKN_ERR_INVALID_ARG;
    }
    memcpy(hr.host, req->host, hlen + 1u);
    memcpy(hr.path, req->path, plen + 1u);
    char reqbuf[NET_HTTP_REQ_MAX];
    size_t reqlen = 0u;
    akn_err_t be = net_http_build_request(&hr, reqbuf, sizeof reqbuf, &reqlen);
    if (be != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    uint64_t t0 = net_now_us();
    if (!connected_now()) {
        out->error = NET_HTTP_ERR_NO_CONN;
        return AKN_OK;
    }
    uint32_t ip = 0u;
    net_http_error_t e =
        resolve_host_ipv4(req->host, &ip, req->dns_timeout_ms, cancel, cancel_ctx);
    if (e != NET_HTTP_ERR_NONE) {
        out->error = e;
        out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
        return AKN_OK;
    }
    int fd = -1;
    e = tcp_connect_bounded(ip, req->port, req->connect_timeout_ms, cancel, cancel_ctx, &fd);
    if (e != NET_HTTP_ERR_NONE) {
        out->error = e;
        out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
        return AKN_OK;
    }
    uint64_t deadline = net_now_us() + (uint64_t)req->read_timeout_ms * 1000ULL;
    tls_session_t *sess = NULL;
    if (req->tls) {
        sess = tls_session_open(fd, req->host, deadline, cancel, cancel_ctx);
        if (sess == NULL) {
            close(fd);
            out->error = NET_HTTP_ERR_TLS;
            out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
            return AKN_OK;
        }
        e = tls_handshake(sess);
        if (e != NET_HTTP_ERR_NONE) {
            tls_session_close(sess);
            close(fd);
            out->error = e;
            out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
            return AKN_OK;
        }
    }
    net_stream_t st = {
        .tls = req->tls,
        .fd = fd,
        .sess = sess,
        .deadline_us = deadline,
        .cancel = cancel,
        .cancel_ctx = cancel_ctx,
    };
    e = stream_write(&st, (const uint8_t *)reqbuf, reqlen);
    if (e == NET_HTTP_ERR_NONE) {
        e = read_http_response(&st, req->method == NET_HTTP_METHOD_HEAD, &out->response);
    }
    if (e != NET_HTTP_ERR_NONE) {
        out->error = e;
    }
    if (sess != NULL) {
        tls_session_close(sess);
    }
    close(fd);
    out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
    return AKN_OK;
}

akn_err_t akn_net_tls_inspect(const akn_net_tls_request_t *req, akn_net_cancel_fn cancel,
                              void *cancel_ctx, akn_net_tls_result_t *out)
{
    if (req == NULL || out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    net_tls_info_init(&out->info);
    out->error = NET_HTTP_ERR_NONE;
    if (req->host[0] == '\0' || req->host[NET_HTTP_HOST_MAX - 1u] != '\0' ||
        req->port == 0u || req->connect_timeout_ms < 100u ||
        req->connect_timeout_ms > 15000u || req->read_timeout_ms < 100u ||
        req->read_timeout_ms > 15000u || req->dns_timeout_ms < 100u ||
        req->dns_timeout_ms > 10000u || strchr(req->host, ':') != NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    char hostbuf[NET_HTTP_HOST_MAX];
    uint16_t parsed_port = 443u;
    if (net_http_parse_host_port(req->host, hostbuf, sizeof hostbuf, 443u, &parsed_port) !=
        AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    (void)parsed_port;
    uint64_t t0 = net_now_us();
    if (!connected_now()) {
        out->error = NET_HTTP_ERR_NO_CONN;
        return AKN_OK;
    }
    uint32_t ip = 0u;
    net_http_error_t e =
        resolve_host_ipv4(req->host, &ip, req->dns_timeout_ms, cancel, cancel_ctx);
    if (e != NET_HTTP_ERR_NONE) {
        out->error = e;
        out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
        return AKN_OK;
    }
    int fd = -1;
    e = tcp_connect_bounded(ip, req->port, req->connect_timeout_ms, cancel, cancel_ctx, &fd);
    if (e != NET_HTTP_ERR_NONE) {
        out->error = e;
        out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
        return AKN_OK;
    }
    uint64_t deadline = net_now_us() + (uint64_t)req->read_timeout_ms * 1000ULL;
    tls_session_t *sess = tls_session_open(fd, req->host, deadline, cancel, cancel_ctx);
    if (sess == NULL) {
        close(fd);
        out->error = NET_HTTP_ERR_TLS;
        out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
        return AKN_OK;
    }
    e = tls_handshake(sess);
    if (e == NET_HTTP_ERR_NONE) {
        const mbedtls_x509_crt *peer = mbedtls_ssl_get_peer_cert(&sess->ssl);
        if (peer == NULL) {
            e = NET_HTTP_ERR_TLS;
        } else {
            tls_info_extract(peer, &out->info);
        }
    }
    tls_session_close(sess);
    close(fd);
    out->error = e;
    out->elapsed_ms = (uint32_t)((net_now_us() - t0) / 1000ULL);
    return AKN_OK;
}
