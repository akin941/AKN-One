/*
 * node_espnow.c — ESP-NOW transport (AKN-0029, ADR-0076).
 * The only esp_now caller in the node firmware. ESP-NOW is plain/unencrypted
 * here (no session or key): lab use only, never on an untrusted network.
 * The receive callback runs in the Wi-Fi task and only copies the frame into
 * a small queue; the command loop drains it (scans and timers must not run in
 * the Wi-Fi task).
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
    uint8_t data[NODE_ESPNOW_MAX_FRAME];
} espnow_item_t;

static const uint8_t k_broadcast[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};

static QueueHandle_t s_queue;
static espnow_item_t s_item;

static void espnow_recv_cb(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    (void)info;
    if (s_queue == NULL || data == NULL || len <= 0 || (size_t)len > NODE_ESPNOW_MAX_FRAME) {
        return;
    }
    s_item.len = (uint16_t)len;
    memcpy(s_item.data, data, (size_t)len);
    (void)xQueueSend(s_queue, &s_item, 0);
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
    esp_now_peer_info_t peer;
    memset(&peer, 0, sizeof(peer));
    memcpy(peer.peer_addr, k_broadcast, sizeof(k_broadcast));
    peer.channel = 0u; /* current Wi-Fi channel (the ESP-NOW channel) */
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    e = esp_now_add_peer(&peer);
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_now_add_peer(broadcast) failed (%d)", (int)e);
        (void)esp_now_unregister_recv_cb();
        (void)esp_now_deinit();
        return AKN_ERR_IO;
    }
    ESP_LOGI(TAG, "ESP-NOW ready (broadcast peer, plain/lab only)");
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

bool node_espnow_poll(uint8_t *out, size_t cap, size_t *out_len)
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
    return true;
}
