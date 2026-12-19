/*
 * node_main.c — ESP32-C3 ESP-NOW helper node entry point (AKN-0029, ADR-0076).
 * Boot: NVS, unassociated Wi-Fi radio on channel 1 (no TX), ESP-NOW broadcast
 * peer + receive queue, command state. Loop (5 ms): drain received frames to
 * node_cmd, tick the bounded deauth/beacon timers. Nothing is transmitted
 * until the node receives a valid command from the main device.
 *
 * Security note: this protocol has no session/key; ESP-NOW is plain. Use on
 * an isolated lab channel with your own devices only.
 */
#include <stddef.h>
#include <stdint.h>

#include "esp_err.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs_flash.h"

#include "node_cmd.h"
#include "node_espnow.h"
#include "node_proto.h"
#include "node_radio.h"

#define NODE_ID_DEFAULT      1u
#define NODE_CHANNEL_DEFAULT 1u
#define NODE_LOOP_MS         5u

static const char *TAG = "akn_node";

static esp_err_t nvs_ready(void)
{
    esp_err_t e = nvs_flash_init();
    if (e == ESP_ERR_NVS_NO_FREE_PAGES || e == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        (void)nvs_flash_erase();
        e = nvs_flash_init();
    }
    return e;
}

void app_main(void)
{
    esp_err_t e = nvs_ready();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "NVS init failed (%d)", (int)e);
    }
    if (node_radio_init(NODE_CHANNEL_DEFAULT) != AKN_OK) {
        ESP_LOGE(TAG, "radio init failed");
        return;
    }
    if (node_espnow_init() != AKN_OK) {
        ESP_LOGE(TAG, "ESP-NOW init failed");
        return;
    }
    node_cmd_init(NODE_ID_DEFAULT);
    ESP_LOGI(TAG, "AKN node v%d node_id=%u channel=%u ready; ESP-NOW plain (lab only)",
             (int)NODE_PROTO_VERSION, (unsigned)NODE_ID_DEFAULT, (unsigned)NODE_CHANNEL_DEFAULT);

    uint8_t frame[NODE_ESPNOW_MAX_FRAME];
    for (;;) {
        uint64_t now_us = (uint64_t)esp_timer_get_time();
        node_cmd_tick(now_us);
        size_t len = 0u;
        uint8_t src[6];
        while (node_espnow_poll(frame, sizeof(frame), &len, src)) {
            node_cmd_set_reply_peer(src);
            node_cmd_handle_frame(frame, len, (uint64_t)esp_timer_get_time());
        }
        vTaskDelay(pdMS_TO_TICKS(NODE_LOOP_MS));
    }
}
