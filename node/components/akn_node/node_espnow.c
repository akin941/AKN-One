/*
 * node_espnow.c — ESP-NOW transport (AKN-0029, ADR-0076).
 * The only esp_now caller in the node firmware. ESP-NOW is plain/unencrypted
 * here (no session or key): lab use only, never on an untrusted network.
 * The receive callback runs in the Wi-Fi task and only copies the frame into
 * a small queue; the command loop drains it (scans and timers must not run in
 * the Wi-Fi task).
 *
 * Replies are sent unicast to the sender of the request (AKN-0039 fix): the
 * S3 accepts unicast ESP-NOW frames from any unencrypted sender, but it does
 * not deliver ESP-NOW broadcast frames to its receive callback, so a
 * broadcast PONG never reaches it.
 */
#include "node_espnow.h"

#include <string.h>

#include "esp_log.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static const char *TAG = "node_espnow";

typedef struct {
    uint16_t len;
    uint8_t src[6];
    uint8_t data[NODE_ESPNOW_MAX_FRAME];
} espnow_item_t;

static const uint8_t k_broadcast[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};

static QueueHandle_t s_queue;
static espnow_item_t s_item;
static uint8_t s_peer_macs[8][6];
static size_t s_peer_n;

static void espnow_recv_cb(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (s_queue == NULL || data == NULL || len <= 0 || (size_t)len > NODE_ESPNOW_MAX_FRAME) {
        return;
    }
    s_item.len = (uint16_t)len;
    memset(s_item.src, 0, sizeof(s_item.src));
    if (info != NULL && info->src_addr != NULL) {
        memcpy(s_item.src, info->src_addr, 6u);
    }
    memcpy(s_item.data, data, (size_t)len);
    (void)xQueueSend(s_queue, &s_item, 0);
}

static akn_err_t ensure_peer(const uint8_t mac[6])
{
    for (size_t i = 0; i < s_peer_n; i++) {
        if (memcmp(s_peer_macs[i], mac, 6u) == 0) {
            return AKN_OK;
        }
    }
    esp_now_peer_info_t p;
    memset(&p, 0, sizeof(p));
    memcpy(p.peer_addr, mac, 6u);
    p.channel = 0u; /* current Wi-Fi channel (the ESP-NOW channel) */
    p.ifidx = WIFI_IF_STA;
    p.encrypt = false;
    esp_err_t e = esp_now_add_peer(&p);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    if (s_peer_n < (sizeof(s_peer_macs) / sizeof(s_peer_macs[0]))) {
        memcpy(s_peer_macs[s_peer_n], mac, 6u);
        s_peer_n++;
    }
    return AKN_OK;
}

akn_err_t node_espnow_init(void)
{
    if (s_queue == NULL) {
        s_queue =
            xQueueCreate((UBaseType_t)NODE_ESPNOW_QUEUE_LEN, (UBaseType_t)sizeof(espnow_item_t));
        if (s_queue == NULL) {
            return AKN_ERR_NO_MEM;
        }
    }
    esp_err_t e = esp_now_init();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_now_init failed (%d)", (int)e);
        return AKN_ERR_IO;
    }
    e = esp_now_register_recv_cb(espnow_recv_cb);
    if (e != ESP_OK) {
        (void)esp_now_deinit();
        return AKN_ERR_IO;
    }
    if (ensure_peer(k_broadcast) != AKN_OK) {
        ESP_LOGE(TAG, "esp_now_add_peer(broadcast) failed");
        (void)esp_now_unregister_recv_cb();
        (void)esp_now_deinit();
        return AKN_ERR_IO;
    }
    ESP_LOGI(TAG, "ESP-NOW ready (broadcast peer; replies unicast to the sender; plain/lab only)");
    return AKN_OK;
}

akn_err_t node_espnow_send_to(const uint8_t mac[6], const uint8_t *data, size_t len)
{
    if (mac == NULL || data == NULL || len == 0u || len > NODE_ESPNOW_MAX_FRAME) {
        return AKN_ERR_INVALID_ARG;
    }
    if (ensure_peer(mac) != AKN_OK) {
        return AKN_ERR_IO;
    }
    esp_err_t e = esp_now_send(mac, data, len);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

akn_err_t node_espnow_send(const uint8_t *data, size_t len)
{
    if (data == NULL || len == 0u || len > NODE_ESPNOW_MAX_FRAME) {
        return AKN_ERR_INVALID_ARG;
    }
    esp_err_t e = esp_now_send(k_broadcast, data, len);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

bool node_espnow_poll(uint8_t *out, size_t cap, size_t *out_len, uint8_t *src)
{
    if (out == NULL || out_len == NULL || s_queue == NULL) {
        return false;
    }
    espnow_item_t item;
    if (xQueueReceive(s_queue, &item, 0) != pdTRUE) {
        return false;
    }
    if ((size_t)item.len > cap) {
        return false;
    }
    memcpy(out, item.data, (size_t)item.len);
    *out_len = (size_t)item.len;
    if (src != NULL) {
        memcpy(src, item.src, 6u);
    }
    return true;
}
