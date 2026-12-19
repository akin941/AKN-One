/*
 * node_link_port.c — the ESP32-S3 ESP-NOW port for akn_node_link (TASKS.md
 * AKN-0030, ADR-0077). Target-only: the only file in the main firmware that
 * calls esp_now_* (and the only Node link caller of esp_wifi_*). It opens the
 * Wi-Fi radio lazily in unassociated WIFI_MODE_STA (no connect, RAM storage,
 * no station config; ESP-NOW rides the Wi-Fi channel, ADR-0069), initialises
 * ESP-NOW with the broadcast peer plus up to 19 unicast node peers (20 total),
 * queues received frames for the app and keeps TX counters from ESP-NOW's send
 * callback. Close is symmetric: callbacks unregistered, ESP-NOW deinit,
 * Wi-Fi stop/deinit. Nothing starts at boot.
 *
 * Single radio: while this port is open the Node link owns the Wi-Fi radio;
 * opening/closing is an app-level handoff (the Node app is the only opener).
 * ESP-NOW is plain/unencrypted: lab channel and owned devices only.
 */
#include "akn_node_link_port.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_now.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"

static const char *TAG = "node_link";

static const uint8_t k_broadcast[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};

static bool s_open;
static bool s_wifi_inited;
static bool s_wifi_started;
static bool s_espnow;
static uint8_t s_channel;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;
static uint32_t s_rx_count;
static QueueHandle_t s_queue;
/* Receive staging copied to the queue: zero-init PSRAM keeps ~2.4 KB out of internal BSS
 * (AKN-0033, ADR-0080); the callback copies it with xQueueSend, no DMA. */
static EXT_RAM_BSS_ATTR akn_node_link_rx_t s_rx_stage;

/* Known peers, including the broadcast peer at index 0 while open. */
static uint8_t s_peers[AKN_NODE_LINK_MAX_PEERS][6];
static size_t s_peer_count;

static bool mac_is_broadcast(const uint8_t mac[6])
{
    return memcmp(mac, k_broadcast, 6u) == 0;
}

static bool mac_is_zero(const uint8_t mac[6])
{
    for (size_t i = 0u; i < 6u; i++) {
        if (mac[i] != 0u) {
            return false;
        }
    }
    return true;
}

static bool peer_find(const uint8_t mac[6])
{
    for (size_t i = 0u; i < s_peer_count; i++) {
        if (memcmp(s_peers[i], mac, 6u) == 0) {
            return true;
        }
    }
    return false;
}

static akn_err_t peer_add_internal(const uint8_t mac[6])
{
    if (mac == NULL || mac_is_zero(mac)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (peer_find(mac)) {
        return AKN_OK;
    }
    if (s_peer_count >= AKN_NODE_LINK_MAX_PEERS) {
        return AKN_ERR_NO_SPACE;
    }
    esp_now_peer_info_t peer;
    memset(&peer, 0, sizeof(peer));
    memcpy(peer.peer_addr, mac, 6u);
    peer.channel = 0u; /* current Wi-Fi channel */
    peer.ifidx = WIFI_IF_STA;
    peer.encrypt = false;
    esp_err_t e = esp_now_add_peer(&peer);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "peer add failed (%d)", (int)e);
        return AKN_ERR_IO;
    }
    memcpy(s_peers[s_peer_count], mac, 6u);
    s_peer_count++;
    return AKN_OK;
}

static void espnow_send_cb(const esp_now_send_info_t *tx_info, esp_now_send_status_t status)
{
    (void)tx_info;
    if (status == ESP_NOW_SEND_SUCCESS) {
        s_tx_ok++;
    } else {
        s_tx_err++;
    }
}

static void espnow_recv_cb(const esp_now_recv_info_t *info, const uint8_t *data, int len)
{
    if (s_queue == NULL || data == NULL || len <= 0 || (size_t)len > AKN_NODE_LINK_MAX_FRAME) {
        return;
    }
    memset(&s_rx_stage, 0, sizeof(s_rx_stage));
    s_rx_stage.timestamp_us = (uint64_t)esp_timer_get_time();
    s_rx_stage.len = (uint16_t)len;
    memcpy(s_rx_stage.data, data, (size_t)len);
    if (info != NULL) {
        if (info->src_addr != NULL) {
            memcpy(s_rx_stage.src_mac, info->src_addr, 6u);
            s_rx_stage.has_src = true;
        }
        if (info->rx_ctrl != NULL) {
            s_rx_stage.rssi = (int8_t)info->rx_ctrl->rssi;
            s_rx_stage.has_rssi = true;
        }
    }
    if (xQueueSend(s_queue, &s_rx_stage, 0) == pdTRUE) {
        s_rx_count++;
    }
}

static void port_down(void)
{
    if (s_espnow) {
        (void)esp_now_unregister_send_cb();
        (void)esp_now_unregister_recv_cb();
        (void)esp_now_deinit();
        s_espnow = false;
    }
    if (s_wifi_started) {
        (void)esp_wifi_stop();
        s_wifi_started = false;
    }
    if (s_wifi_inited) {
        (void)esp_wifi_deinit();
        s_wifi_inited = false;
    }
    if (s_queue != NULL) {
        xQueueReset(s_queue);
    }
    s_peer_count = 0u;
    s_open = false;
    s_channel = 0u;
}

akn_err_t akn_node_link_open(uint8_t channel)
{
    if (channel < AKN_NODE_LINK_CHANNEL_MIN || channel > AKN_NODE_LINK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        return akn_node_link_set_channel(channel);
    }
    if (s_queue == NULL) {
        s_queue = xQueueCreate((UBaseType_t)AKN_NODE_LINK_RX_QUEUE_LEN,
                               (UBaseType_t)sizeof(akn_node_link_rx_t));
        if (s_queue == NULL) {
            return AKN_ERR_NO_MEM;
        }
    }
    xQueueReset(s_queue);

    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return AKN_ERR_IO;
    }
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    e = esp_wifi_init(&cfg);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    s_wifi_inited = true;
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    /* Unassociated station interface: no esp_wifi_connect(), no config. */
    e = esp_wifi_set_mode(WIFI_MODE_STA);
    if (e != ESP_OK) {
        port_down();
        return AKN_ERR_IO;
    }
    e = esp_wifi_start();
    if (e != ESP_OK) {
        port_down();
        return AKN_ERR_IO;
    }
    s_wifi_started = true;
    /* ESP-NOW needs the radio awake between frames: modem sleep drops unsolicited
     * broadcasts (PONG from the node was missed with the default WIFI_PS_MIN_MODEM). */
    (void)esp_wifi_set_ps(WIFI_PS_NONE);
    e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    if (e != ESP_OK) {
        port_down();
        return AKN_ERR_IO;
    }
    e = esp_now_init();
    if (e != ESP_OK) {
        ESP_LOGE(TAG, "esp_now_init failed (%d)", (int)e);
        port_down();
        return AKN_ERR_IO;
    }
    s_espnow = true;
    e = esp_now_register_recv_cb(espnow_recv_cb);
    if (e != ESP_OK) {
        port_down();
        return AKN_ERR_IO;
    }
    e = esp_now_register_send_cb(espnow_send_cb);
    if (e != ESP_OK) {
        port_down();
        return AKN_ERR_IO;
    }
    s_open = true;
    s_channel = channel;
    s_peer_count = 0u;
    akn_err_t perr = peer_add_internal(k_broadcast);
    if (perr != AKN_OK) {
        port_down();
        return perr;
    }
    s_tx_ok = 0u;
    s_tx_err = 0u;
    s_rx_count = 0u;
    ESP_LOGI(TAG, "node link open ch=%u (ESP-NOW plain, lab only; single radio)", (unsigned)channel);
    return AKN_OK;
}

void akn_node_link_close(void)
{
    if (!s_open) {
        return;
    }
    port_down();
    ESP_LOGI(TAG, "node link closed");
}

akn_err_t akn_node_link_set_channel(uint8_t channel)
{
    if (channel < AKN_NODE_LINK_CHANNEL_MIN || channel > AKN_NODE_LINK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (channel == s_channel) {
        return AKN_OK;
    }
    esp_err_t e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    s_channel = channel;
    return AKN_OK;
}

akn_err_t akn_node_link_peer_add(const uint8_t mac[6])
{
    if (mac == NULL || mac_is_broadcast(mac)) {
        return AKN_ERR_INVALID_ARG;
    }
    return peer_add_internal(mac);
}

akn_err_t akn_node_link_peer_remove(const uint8_t mac[6])
{
    if (mac == NULL || mac_is_broadcast(mac)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    for (size_t i = 0u; i < s_peer_count; i++) {
        if (memcmp(s_peers[i], mac, 6u) == 0) {
            esp_err_t e = esp_now_del_peer(mac);
            if (e != ESP_OK) {
                return AKN_ERR_IO;
            }
            for (size_t j = i; j + 1u < s_peer_count; j++) {
                memcpy(s_peers[j], s_peers[j + 1u], 6u);
            }
            s_peer_count--;
            return AKN_OK;
        }
    }
    return AKN_ERR_NOT_FOUND;
}

akn_err_t akn_node_link_send(const uint8_t *dst_mac, const uint8_t *frame, size_t len)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > AKN_NODE_LINK_MAX_FRAME) {
        return AKN_ERR_INVALID_ARG;
    }
    const uint8_t *dst = dst_mac;
    if (dst == NULL || mac_is_broadcast(dst)) {
        dst = k_broadcast;
    } else {
        akn_err_t err = peer_add_internal(dst);
        if (err != AKN_OK) {
            return err;
        }
    }
    esp_err_t e = esp_now_send(dst, frame, len);
    if (e != ESP_OK) {
        s_tx_err++;
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

bool akn_node_link_rx_poll(akn_node_link_rx_t *out)
{
    if (out == NULL || !s_open || s_queue == NULL) {
        return false;
    }
    return xQueueReceive(s_queue, out, 0) == pdTRUE;
}

void akn_node_link_port_stats(akn_node_link_port_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->open = s_open;
    out->channel = s_channel;
    out->tx_ok = s_tx_ok;
    out->tx_err = s_tx_err;
    out->rx_count = s_rx_count;
    out->peers = (uint8_t)s_peer_count;
}
