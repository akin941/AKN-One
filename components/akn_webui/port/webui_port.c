/*
 * webui_port.c — the ESP32-S3 softAP + lwIP TCP port for the AKN ONE Web UI
 * (TASKS.md AKN-0037, ADR-0085). Target-only: the only file that starts the
 * Web UI softAP, configures the AP netif and uses lwIP BSD sockets here.
 * The pure HTTP/server cores own parsing, routes, auth, CSRF, lockout and
 * responses; this port feeds them sockets and wires the Wi-Fi side.
 *
 * Radio calls (esp_wifi_init/deinit/set_storage/set_mode AP/start/stop/
 * set_config/ap_get_sta_list, esp_netif_init/create_default_wifi_ap/destroy)
 * and the TCP socket calls are listed in scripts/check_radio_policy.py for
 * this file alone. Nothing runs at boot; close tears everything down.
 */
#include "akn_webui_port.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/select.h>
#include <sys/time.h>

#include "akn_board.h"
#include "akn_log.h"
#include "esp_app_desc.h"
#include "esp_attr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_netif.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "esp_wifi_default.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"
#include "lwip/inet.h"
#include "lwip/sockets.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "web_http_core.h"
#include "web_server_core.h"
#include "webui_services.h"

#define WEBUI_TASK_STACK 8192u
#define WEBUI_TASK_PRIO  4u
#define WEBUI_CORE       0 /* the UI task runs on core 1 */
#define WEBUI_POLL_MS    50u
#define WEBUI_AP_CHANNEL 6u
#define WEBUI_MAX_STATIONS 4

static bool s_open;
static bool s_run;
static bool s_wifi_inited;
static bool s_wifi_started;
static bool s_http_running;
static esp_netif_t *s_netif;
static int s_listen_fd = -1;
static TaskHandle_t s_task;
static SemaphoreHandle_t s_task_done;
static char *s_req_bufs;
static char *s_resp_buf;
/* Large zero-initialised server state lives in PSRAM (ADR-0080 pattern; keeps the
 * internal-RAM floor for the production heap check, AKN-0039 fix). */
static EXT_RAM_BSS_ATTR web_server_t s_server;
static char s_password[AKN_WEBUI_PASSWORD_LEN + 1u];
static uint32_t s_last_logged_requests;

/* ---- RNG, password persistence and status ------------------------------------------------ */

static uint32_t rng_esp(void *ctx)
{
    (void)ctx;
    uint32_t v = 0u;
    esp_fill_random(&v, sizeof v);
    return v;
}

/* Load the stored passphrase or create and commit a new 8-character one.
 * NVS namespace "akn_webui", key "ap_pass"; falls back to a RAM-only
 * passphrase when NVS cannot be opened (e.g. no partition). */
static void load_password(void)
{
    nvs_handle_t h;
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        if (nvs_flash_erase() == ESP_OK) {
            e = nvs_flash_init();
        }
    }
    if (e == ESP_OK && nvs_open("akn_webui", NVS_READWRITE, &h) == ESP_OK) {
        char buf[32];
        size_t len = sizeof buf;
        if (nvs_get_str(h, "ap_pass", buf, &len) == ESP_OK && web_secret_valid(buf)) {
            memcpy(s_password, buf, WEB_SECRET_LEN + 1u);
            nvs_close(h);
            return;
        }
        (void)web_secret_generate(s_password, sizeof s_password, rng_esp, NULL);
        if (nvs_set_str(h, "ap_pass", s_password) == ESP_OK) {
            (void)nvs_commit(h);
        }
        nvs_close(h);
        AKN_LOGI("webui", "password created (nvs)");
        return;
    }
    (void)web_secret_generate(s_password, sizeof s_password, rng_esp, NULL);
    AKN_LOGI("webui", "password created (ram)");
}

static void fill_status(void *ctx, web_status_t *st)
{
    (void)ctx;
    memset(st, 0, sizeof *st);
    const esp_app_desc_t *desc = esp_app_get_description();
    const char *ver = (desc != NULL && desc->version[0] != '\0') ? desc->version : "dev";
    (void)snprintf(st->fw_version, sizeof st->fw_version, "%s", ver);
    const char *commit = "";
    const char *g = strstr(ver, "-g");
    if (g != NULL) {
        g += 2;
        size_t n = 0u;
        while (g[n] != '\0' && g[n] != '-' && n + 1u < sizeof st->fw_commit) {
            st->fw_commit[n] = g[n];
            n++;
        }
        st->fw_commit[n] = '\0';
        commit = st->fw_commit;
    }
    if (commit[0] == '\0') {
        (void)snprintf(st->fw_commit, sizeof st->fw_commit, "%s", ver);
    }
    const char *board = akn_board_name();
    (void)snprintf(st->board, sizeof st->board, "%s", board != NULL ? board : "—");
    st->uptime_s = (uint32_t)(esp_timer_get_time() / 1000000);
    st->heap_free = (uint32_t)heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
    st->node_status[0] = '\0'; /* node status is not wired while the AP owns the radio */
    wifi_sta_list_t list;
    memset(&list, 0, sizeof list);
    if (esp_wifi_ap_get_sta_list(&list) == ESP_OK && list.num > 0) {
        st->clients = (uint32_t)list.num;
    }
    const web_http_services_t *svc = webui_services_get();
    if (svc != NULL && svc->status_extra != NULL) {
        svc->status_extra(NULL, st);
    }
}

/* ---- socket-like ops over lwIP BSD sockets ----------------------------------------------- */

static int net_accept(void *ctx)
{
    (void)ctx;
    if (s_listen_fd < 0) {
        return -1;
    }
    int fd = accept(s_listen_fd, NULL, NULL);
    if (fd < 0) {
        return -1;
    }
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) {
        (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    }
    return fd;
}

static long net_recv(void *ctx, int fd, void *buf, size_t len)
{
    (void)ctx;
    ssize_t n = recv(fd, buf, len, 0);
    if (n > 0) {
        return (long)n;
    }
    if (n == 0) {
        return 0;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR) {
        return WEB_NET_AGAIN;
    }
    return -1;
}

static long net_send(void *ctx, int fd, const void *buf, size_t len)
{
    (void)ctx;
    const char *p = (const char *)buf;
    size_t sent = 0u;
    uint64_t deadline_ms = (uint64_t)(esp_timer_get_time() / 1000) + WEB_SERVER_TIMEOUT_MS;
    while (sent < len) {
        ssize_t n = send(fd, p + sent, len - sent, 0);
        if (n > 0) {
            sent += (size_t)n;
            continue;
        }
        if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) {
            uint64_t now_ms = (uint64_t)(esp_timer_get_time() / 1000);
            if (now_ms >= deadline_ms) {
                return -1;
            }
            fd_set wfds;
            FD_ZERO(&wfds);
            FD_SET(fd, &wfds);
            struct timeval tv = {.tv_sec = 0, .tv_usec = 50000};
            (void)select(fd + 1, NULL, &wfds, NULL, &tv);
            continue;
        }
        return -1;
    }
    return (long)sent;
}

static void net_close(void *ctx, int fd)
{
    (void)ctx;
    if (fd >= 0) {
        close(fd);
    }
}

static void net_wait(void *ctx, uint32_t timeout_ms)
{
    (void)ctx;
    uint32_t ms = timeout_ms > 0u ? timeout_ms : WEBUI_POLL_MS;
    vTaskDelay(pdMS_TO_TICKS(ms));
}

static uint64_t net_now_ms(void *ctx)
{
    (void)ctx;
    return (uint64_t)(esp_timer_get_time() / 1000);
}

static const web_net_ops_t s_ops = {
    .ctx = NULL,
    .accept = net_accept,
    .recv = net_recv,
    .send = net_send,
    .close = net_close,
    .wait = net_wait,
    .now_ms = net_now_ms,
};

static void serve_task(void *arg)
{
    (void)arg;
    while (s_run) {
        web_server_step(&s_server, &s_ops);
        uint32_t reqs = s_server.http.requests;
        if (reqs != s_last_logged_requests) {
            s_last_logged_requests = reqs;
            AKN_LOGI("webui", "request n=%lu status=%u",
                     (unsigned long)reqs, (unsigned)s_server.http.last_status);
        }
        if (!s_run) {
            break;
        }
        net_wait(NULL, WEBUI_POLL_MS);
    }
    web_server_close_all(&s_server, &s_ops);
    if (s_listen_fd >= 0) {
        close(s_listen_fd);
        s_listen_fd = -1;
    }
    if (s_task_done != NULL) {
        xSemaphoreGive(s_task_done);
    }
    vTaskDelete(NULL);
}

/* ---- lifecycle --------------------------------------------------------------------------- */

static void port_teardown(void)
{
    s_run = false;
    if (s_task != NULL) {
        if (s_task_done == NULL ||
            xSemaphoreTake(s_task_done, pdMS_TO_TICKS(1500)) != pdTRUE) {
            vTaskDelete(s_task);
        }
        s_task = NULL;
    }
    if (s_task_done != NULL) {
        vSemaphoreDelete(s_task_done);
        s_task_done = NULL;
    }
    if (s_listen_fd >= 0) {
        close(s_listen_fd);
        s_listen_fd = -1;
    }
    if (s_req_bufs != NULL) {
        heap_caps_free(s_req_bufs);
        s_req_bufs = NULL;
    }
    if (s_resp_buf != NULL) {
        heap_caps_free(s_resp_buf);
        s_resp_buf = NULL;
    }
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
    s_http_running = false;
    s_open = false;
}

akn_err_t akn_webui_open(void)
{
    if (s_open) {
        return AKN_ERR_STATE;
    }
    memset(&s_server, 0, sizeof s_server);
    s_last_logged_requests = 0u;

    /* Request slots (4 * 8 KB) and one response buffer prefer PSRAM. */
    const size_t req_bytes = (size_t)WEB_SERVER_MAX_CLIENTS * (size_t)WEB_HTTP_MAX_REQUEST;
    s_req_bufs = heap_caps_calloc(1u, req_bytes, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_req_bufs == NULL) {
        s_req_bufs = heap_caps_calloc(1u, req_bytes, MALLOC_CAP_8BIT);
    }
    /* One response buffer: headers + a 256 KB download body (no streaming). */
    s_resp_buf = heap_caps_calloc(1u, WEB_HTTP_MAX_RESPONSE, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (s_resp_buf == NULL) {
        s_resp_buf = heap_caps_calloc(1u, WEB_HTTP_MAX_RESPONSE, MALLOC_CAP_8BIT);
    }
    if (s_req_bufs == NULL || s_resp_buf == NULL) {
        port_teardown();
        return AKN_ERR_NO_MEM;
    }

    load_password();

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
    const size_t slen = strlen(AKN_WEBUI_SSID);
    memcpy(wc.ap.ssid, AKN_WEBUI_SSID, slen);
    wc.ap.ssid_len = (uint8_t)slen;
    wc.ap.channel = WEBUI_AP_CHANNEL;
    wc.ap.ssid_hidden = 0;
    wc.ap.max_connection = WEBUI_MAX_STATIONS;
    wc.ap.authmode = WIFI_AUTH_WPA2_PSK;
    (void)snprintf((char *)wc.ap.password, sizeof wc.ap.password, "%s", s_password);
    if (esp_wifi_set_config(WIFI_IF_AP, &wc) != ESP_OK || esp_wifi_start() != ESP_OK) {
        port_teardown();
        return AKN_ERR_IO;
    }
    s_wifi_started = true;

    int fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (fd < 0) {
        port_teardown();
        return AKN_ERR_IO;
    }
    int one = 1;
    (void)setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    struct sockaddr_in addr;
    memset(&addr, 0, sizeof addr);
    addr.sin_family = AF_INET;
    addr.sin_port = htons(80);
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(fd, (struct sockaddr *)&addr, sizeof addr) != 0 ||
        listen(fd, (int)WEB_SERVER_MAX_CLIENTS) != 0) {
        close(fd);
        port_teardown();
        return AKN_ERR_IO;
    }
    int fl = fcntl(fd, F_GETFL, 0);
    if (fl >= 0) {
        (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
    }
    s_listen_fd = fd;

    if (web_server_init(&s_server, s_password, rng_esp, NULL, s_req_bufs, s_resp_buf,
                        WEB_HTTP_MAX_RESPONSE, fill_status, NULL) != AKN_OK) {
        port_teardown();
        return AKN_ERR_IO;
    }
    web_http_set_services(&s_server.http, webui_services_get());
    s_task_done = xSemaphoreCreateBinary();
    if (s_task_done == NULL) {
        port_teardown();
        return AKN_ERR_NO_MEM;
    }
    s_run = true;
    if (xTaskCreate(serve_task, "akn_webui", WEBUI_TASK_STACK, NULL, WEBUI_TASK_PRIO,
                    &s_task) != pdPASS) {
        s_task = NULL;
        s_run = false;
        port_teardown();
        return AKN_ERR_NO_MEM;
    }
    s_http_running = true;
    s_open = true;
    AKN_LOGI("webui", "open ssid=%s ap=%s", AKN_WEBUI_SSID, AKN_WEBUI_IP);
    return AKN_OK;
}

void akn_webui_close(void)
{
    if (!s_open && !s_wifi_inited && !s_wifi_started && s_netif == NULL && s_task == NULL &&
        s_listen_fd < 0 && s_req_bufs == NULL && s_resp_buf == NULL && s_task_done == NULL) {
        return;
    }
    bool was_open = s_open;
    port_teardown();
    if (was_open) {
        AKN_LOGI("webui", "closed");
    }
}

void akn_webui_stats(akn_webui_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    memset(out, 0, sizeof *out);
    out->open = s_open;
    out->http_running = s_http_running;
    (void)snprintf(out->ssid, sizeof out->ssid, "%s", AKN_WEBUI_SSID);
    if (s_password[0] != '\0') {
        (void)snprintf(out->password, sizeof out->password, "%s", s_password);
    }
    if (!s_open) {
        return;
    }
    wifi_sta_list_t list;
    memset(&list, 0, sizeof list);
    if (esp_wifi_ap_get_sta_list(&list) == ESP_OK && list.num > 0) {
        out->station_count = (uint16_t)list.num;
    }
    out->requests = s_server.http.requests;
    out->rejects = s_server.http.rejects;
    out->last_status = s_server.http.last_status;
    out->has_request = s_server.http.requests > 0u;
    if (out->has_request) {
        uint64_t now_ms = (uint64_t)(esp_timer_get_time() / 1000);
        uint64_t last = s_server.http.last_request_ms;
        uint64_t age_ms = now_ms >= last ? now_ms - last : 0u;
        uint64_t age_s = age_ms / 1000u;
        out->last_request_age_s = age_s > UINT32_MAX ? UINT32_MAX : (uint32_t)age_s;
    }
}
