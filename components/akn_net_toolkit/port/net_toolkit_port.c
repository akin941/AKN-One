/*
 * net_toolkit_port.c — ESP32-S3 station-mode network port for the Network
 * Toolkit (TASKS.md AKN-0016, ADR-0065). Target-only: the only file in
 * acn_net_toolkit that touches esp_wifi, esp_netif or lwIP. Nothing runs at
 * boot; the app opens the station on an explicit confirmed connect and
 * close() disconnects and brings the radio back to idle.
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
#include "net_conn.h"
#include "net_subnet.h"
#include "ping/ping_sock.h"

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
