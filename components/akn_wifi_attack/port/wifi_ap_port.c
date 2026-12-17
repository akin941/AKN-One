/*
 * wifi_ap_port.c — the ESP32-S3 evil-twin AP/HTTP/DNS port (TASKS.md
 * AKN-0008, ADR-0059). Target-only: the only code that starts a softAP, an
 * esp_http_server and a lwIP UDP/53 responder.
 */
#include "akn_wifi_ap_port.h"

#include <string.h>

#include "captive_dns_core.h"
#include "esp_event.h"
#include "esp_http_server.h"
#include "esp_netif.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"

#define AP_HTTP_TASK_STACK   8192u
#define AP_DNS_TASK_STACK    4096u
#define AP_DNS_TASK_PRIO     5u
#define AP_DNS_POLL_MS       200u

static bool s_open;
static bool s_wifi_inited;
static bool s_wifi_started;
static esp_netif_t *s_netif;
static portal_cfg_t s_cfg;
static akn_wifi_ap_capture_cb s_capture_cb;
static void *s_capture_ctx;

static httpd_handle_t s_httpd;
static bool s_http_running;

static int s_dns_sock = -1;
static TaskHandle_t s_dns_task;
static SemaphoreHandle_t s_dns_done;
static volatile bool s_dns_run;
static bool s_dns_running;
static uint8_t s_portal_ip[4];

static uint32_t s_http_requests;
static uint32_t s_http_posts;
static uint32_t s_http_rejects;
static uint32_t s_dns_queries;
static uint32_t s_dns_answers;

static const char k_saved_page[] =
    "<!DOCTYPE html><html><head><meta charset=\"utf-8\">"
    "<meta name=\"viewport\" content=\"width=device-width,initial-scale=1\">"
    "<title>Saved</title></head><body><h1>Saved</h1>"
    "<p>You may close this page.</p></body></html>";

/* ---- HTTP handlers ----------------------------------------------------------------------- */

static esp_err_t http_get_portal(httpd_req_t *req)
{
    char html[PORTAL_HTML_MAX];
    size_t len = 0u;
    if (portal_template_render((portal_template_t)s_cfg.template_id, html, sizeof html, &len) !=
        AKN_OK) {
        httpd_resp_set_status(req, "500 Internal Server Error");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "template error", HTTPD_RESP_USE_STRLEN);
    }
    s_http_requests++;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, html, (ssize_t)len);
}

static void client_ip_from_req(httpd_req_t *req, char out[PORTAL_CLIENT_IP_MAX])
{
    out[0] = '\0';
    int fd = httpd_req_to_sockfd(req);
    if (fd >= 0) {
        struct sockaddr_in sa;
        memset(&sa, 0, sizeof sa);
        socklen_t sl = sizeof sa;
        if (getpeername(fd, (struct sockaddr *)&sa, &sl) == 0) {
            const char *ip = inet_ntoa(sa.sin_addr);
            if (ip != NULL) {
                size_t n = strlen(ip);
                if (n > 0u && n < PORTAL_CLIENT_IP_MAX) {
                    memcpy(out, ip, n + 1u);
                }
            }
        }
    }
    if (out[0] == '\0') {
        memcpy(out, "0.0.0.0", 8u);
    }
}

static esp_err_t http_post_submit(httpd_req_t *req)
{
    if (req->content_len == 0u || req->content_len > PORTAL_FORM_MAX_BODY) {
        s_http_rejects++;
        httpd_resp_set_status(req, "413 Payload Too Large");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "form too large", HTTPD_RESP_USE_STRLEN);
    }

    char body[PORTAL_FORM_MAX_BODY + 1u];
    size_t want = req->content_len;
    size_t got = 0u;
    int timeouts = 0;
    while (got < want) {
        int r = httpd_req_recv(req, &body[got], want - got);
        if (r == HTTPD_SOCK_ERR_TIMEOUT) {
            if (++timeouts > 3) {
                break;
            }
            continue;
        }
        if (r <= 0) {
            break;
        }
        got += (size_t)r;
    }
    if (got != want) {
        s_http_rejects++;
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "incomplete body", HTTPD_RESP_USE_STRLEN);
    }

    portal_form_t form;
    if (portal_form_parse(body, got, &form) != AKN_OK) {
        s_http_rejects++;
        httpd_resp_set_status(req, "400 Bad Request");
        httpd_resp_set_type(req, "text/plain");
        return httpd_resp_send(req, "bad form", HTTPD_RESP_USE_STRLEN);
    }

    portal_capture_t capture;
    memset(&capture, 0, sizeof capture);
    int64_t now_us = esp_timer_get_time();
    capture.timestamp_ms = (now_us > 0) ? (uint64_t)now_us / 1000u : 0u;
    client_ip_from_req(req, capture.client_ip);
    capture.form = form;

    if (s_capture_cb != NULL) {
        s_capture_cb(s_capture_ctx, &capture);
    }
    s_http_posts++;
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, k_saved_page, HTTPD_RESP_USE_STRLEN);
}

static void http_stop(void)
{
    if (s_httpd != NULL) {
        (void)httpd_stop(s_httpd);
        s_httpd = NULL;
    }
    s_http_running = false;
}

static akn_err_t http_start(void)
{
    httpd_config_t hcfg = HTTPD_DEFAULT_CONFIG();
    hcfg.server_port = 80;
    hcfg.stack_size = AP_HTTP_TASK_STACK;
    hcfg.max_uri_handlers = 4;
    hcfg.uri_match_fn = httpd_uri_match_wildcard;
    hcfg.lru_purge_enable = true;

    httpd_handle_t server = NULL;
    if (httpd_start(&server, &hcfg) != ESP_OK) {
        return AKN_ERR_IO;
    }
    s_httpd = server;

    httpd_uri_t get_uri = {
        .uri = "/*",
        .method = HTTP_GET,
        .handler = http_get_portal,
        .user_ctx = NULL,
    };
    httpd_uri_t post_uri = {
        .uri = "/submit",
        .method = HTTP_POST,
        .handler = http_post_submit,
        .user_ctx = NULL,
    };
    if (httpd_register_uri_handler(s_httpd, &get_uri) != ESP_OK ||
        httpd_register_uri_handler(s_httpd, &post_uri) != ESP_OK) {
        http_stop();
        return AKN_ERR_IO;
    }
    s_http_running = true;
    return AKN_OK;
}

/* ---- DNS responder ----------------------------------------------------------------------- */

static void dns_task(void *arg)
{
    (void)arg;
    uint8_t req_buf[CAPTIVE_DNS_MAX_QUERY];
    uint8_t resp_buf[CAPTIVE_DNS_MAX_RESPONSE];
    while (s_dns_run && s_dns_sock >= 0) {
        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(s_dns_sock, &rfds);
        struct timeval tv;
        tv.tv_sec = 0;
        tv.tv_usec = (long)AP_DNS_POLL_MS * 1000L;
        int ready = select(s_dns_sock + 1, &rfds, NULL, NULL, &tv);
        if (!s_dns_run || s_dns_sock < 0) {
            break;
        }
        if (ready <= 0 || !FD_ISSET(s_dns_sock, &rfds)) {
            continue;
        }
        struct sockaddr_in from;
        memset(&from, 0, sizeof from);
        socklen_t from_len = sizeof from;
        ssize_t n = recvfrom(s_dns_sock, req_buf, sizeof req_buf, 0, (struct sockaddr *)&from,
                             &from_len);
        if (n <= 0) {
            continue;
        }
        s_dns_queries++;
        size_t rlen = captive_dns_respond(req_buf, (size_t)n, s_portal_ip, resp_buf,
                                          sizeof resp_buf);
        if (rlen > 0u) {
            ssize_t sent = sendto(s_dns_sock, resp_buf, rlen, 0, (struct sockaddr *)&from,
                                  from_len);
            if (sent == (ssize_t)rlen) {
                s_dns_answers++;
            }
        }
    }
    if (s_dns_done != NULL) {
        xSemaphoreGive(s_dns_done);
    }
    vTaskDelete(NULL);
}

static void dns_stop(void)
{
    s_dns_run = false;
    if (s_dns_task != NULL) {
        if (s_dns_done == NULL ||
            xSemaphoreTake(s_dns_done, pdMS_TO_TICKS(1000)) != pdTRUE) {
            vTaskDelete(s_dns_task);
        }
        s_dns_task = NULL;
    }
    if (s_dns_done != NULL) {
        vSemaphoreDelete(s_dns_done);
        s_dns_done = NULL;
    }
    if (s_dns_sock >= 0) {
        close(s_dns_sock);
        s_dns_sock = -1;
    }
    s_dns_running = false;
}

static akn_err_t dns_start(uint32_t portal_ip_net)
{
    /* inet_addr() returns network-order bytes; copy them as stored so the
     * A-record RDATA is correct regardless of host endianness. */
    memcpy(s_portal_ip, &portal_ip_net, sizeof s_portal_ip);

    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (fd < 0) {
        return AKN_ERR_IO;
    }
    s_dns_sock = fd;
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(53);
    addr.sin_addr.s_addr = portal_ip_net; /* bind to the AP address only */
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0) {
        close(fd);
        s_dns_sock = -1;
        return AKN_ERR_IO;
    }

    s_dns_done = xSemaphoreCreateBinary();
    if (s_dns_done == NULL) {
        close(fd);
        s_dns_sock = -1;
        return AKN_ERR_NO_MEM;
    }
    s_dns_run = true;
    if (xTaskCreate(dns_task, "portal_dns", AP_DNS_TASK_STACK, NULL, AP_DNS_TASK_PRIO,
                    &s_dns_task) != pdPASS) {
        s_dns_run = false;
        s_dns_task = NULL;
        vSemaphoreDelete(s_dns_done);
        s_dns_done = NULL;
        close(fd);
        s_dns_sock = -1;
        return AKN_ERR_NO_MEM;
    }
    s_dns_running = true;
    return AKN_OK;
}

/* ---- AP lifecycle ------------------------------------------------------------------------ */

static void port_teardown(void)
{
    dns_stop();
    http_stop();
    if (s_wifi_started) {
        (void)esp_wifi_stop();
        s_wifi_started = false;
    }
    if (s_wifi_inited) {
        (void)esp_wifi_deinit();
        s_wifi_inited = false;
    }
    if (s_netif != NULL) {
        esp_netif_destroy(s_netif);
        s_netif = NULL;
    }
    s_open = false;
    s_capture_cb = NULL;
    s_capture_ctx = NULL;
}

akn_err_t akn_wifi_ap_open(const portal_cfg_t *cfg, akn_wifi_ap_capture_cb cb, void *ctx)
{
    if (portal_cfg_validate(cfg) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        return AKN_ERR_STATE;
    }

    s_capture_cb = cb;
    s_capture_ctx = ctx;
    s_cfg = *cfg;
    s_http_requests = 0u;
    s_http_posts = 0u;
    s_http_rejects = 0u;
    s_dns_queries = 0u;
    s_dns_answers = 0u;

    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        port_teardown();
        return AKN_ERR_IO;
    }
    e = esp_netif_init();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        port_teardown();
        return AKN_ERR_IO;
    }
    s_netif = esp_netif_create_default_wifi_ap();
    if (s_netif == NULL) {
        port_teardown();
        return AKN_ERR_IO;
    }

    wifi_init_config_t init = WIFI_INIT_CONFIG_DEFAULT();
    if (esp_wifi_init(&init) != ESP_OK) {
        port_teardown();
        return AKN_ERR_IO;
    }
    s_wifi_inited = true;
    if (esp_wifi_set_storage(WIFI_STORAGE_RAM) != ESP_OK ||
        esp_wifi_set_mode(WIFI_MODE_AP) != ESP_OK) {
        port_teardown();
        return AKN_ERR_IO;
    }

    wifi_config_t wc;
    memset(&wc, 0, sizeof wc);
    memcpy(wc.ap.ssid, s_cfg.ssid, s_cfg.ssid_len);
    wc.ap.ssid_len = s_cfg.ssid_len;
    wc.ap.channel = s_cfg.channel;
    wc.ap.ssid_hidden = 0;
    wc.ap.max_connection = 4;
    if (s_cfg.security == PORTAL_SEC_WPA2_PSK) {
        wc.ap.authmode = WIFI_AUTH_WPA2_PSK;
        memcpy(wc.ap.password, s_cfg.password, strlen(s_cfg.password) + 1u);
    } else {
        wc.ap.authmode = WIFI_AUTH_OPEN;
    }
    if (esp_wifi_set_config(WIFI_IF_AP, &wc) != ESP_OK || esp_wifi_start() != ESP_OK) {
        port_teardown();
        return AKN_ERR_IO;
    }
    s_wifi_started = true;

    akn_err_t err = http_start();
    if (err != AKN_OK) {
        port_teardown();
        return err;
    }
    uint32_t portal_ip = inet_addr(AKN_WIFI_AP_PORTAL_IP);
    err = dns_start(portal_ip);
    if (err != AKN_OK) {
        port_teardown();
        return err;
    }

    s_open = true;
    return AKN_OK;
}

void akn_wifi_ap_close(void)
{
    if (!s_open && !s_wifi_inited && s_netif == NULL && s_httpd == NULL && s_dns_sock < 0 &&
        s_dns_task == NULL) {
        return;
    }
    port_teardown();
}

akn_err_t akn_wifi_ap_client_count(uint16_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *out = 0u;
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    wifi_sta_list_t list;
    memset(&list, 0, sizeof list);
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) {
        return AKN_ERR_IO;
    }
    if (list.num > 0) {
        uint32_t n = (uint32_t)list.num;
        if (n > UINT16_MAX) {
            n = UINT16_MAX;
        }
        *out = (uint16_t)n;
    }
    return AKN_OK;
}

akn_err_t akn_wifi_ap_client_list(uint8_t (*macs)[6], size_t cap, uint16_t *count)
{
    if (count == NULL || (cap > 0u && macs == NULL)) {
        return AKN_ERR_INVALID_ARG;
    }
    *count = 0u;
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    wifi_sta_list_t list;
    memset(&list, 0, sizeof list);
    if (esp_wifi_ap_get_sta_list(&list) != ESP_OK) {
        return AKN_ERR_IO;
    }
    size_t n = (list.num > 0) ? (size_t)list.num : 0u;
    size_t copy = (n < cap) ? n : cap;
    for (size_t i = 0u; i < copy; i++) {
        memcpy(macs[i], list.sta[i].mac, 6u);
    }
    if (n > UINT16_MAX) {
        n = UINT16_MAX;
    }
    *count = (uint16_t)n;
    return AKN_OK;
}

void akn_wifi_ap_stats(akn_wifi_ap_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->open = s_open;
    out->http_running = s_http_running;
    out->dns_running = s_dns_running;
    out->http_requests = s_http_requests;
    out->http_posts = s_http_posts;
    out->http_rejects = s_http_rejects;
    out->dns_queries = s_dns_queries;
    out->dns_answers = s_dns_answers;
}
