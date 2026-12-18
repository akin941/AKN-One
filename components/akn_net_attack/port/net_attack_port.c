/*
 * net_attack_port.c — the ESP32-S3 Wi-Fi port for akn_net_attack
 * (AKN-0022, ADR-0071). Target-only: the only file in the component that
 * touches esp_wifi. It opens a bare unassociated WIFI_MODE_STA interface
 * (RAM storage, never connects, writes no station config), tunes one
 * channel, transmits raw 802.11 data frames with esp_wifi_80211_tx and
 * stages promiscuous RX (mgmt+data+ctrl filter) into a bounded queue. Close
 * always disables promiscuous, stops and deinitialises the radio.
 */
#include "akn_net_attack_port.h"

#include <string.h>

#include "esp_attr.h"
#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"

#define ATTACK_IF  WIFI_IF_STA
#define ATTACK_LEN 2346 /* 802.11 maximum frame octets */

static bool s_open;
static bool s_monitor;
static uint8_t s_channel;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;
static uint32_t s_rx_count;

static QueueHandle_t s_rx_queue;
/* Receive staging copied to the queue: zero-init PSRAM keeps ~2.4 KB out of internal BSS
 * (AKN-0033, ADR-0080); the callback copies it with xQueueSend, no DMA. */
static EXT_RAM_BSS_ATTR akn_net_attack_rx_frame_t s_rx_stage;

static void promisc_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    if (buf == NULL || s_rx_queue == NULL) {
        return;
    }
    if (type != WIFI_PKT_MGMT && type != WIFI_PKT_DATA && type != WIFI_PKT_CTRL) {
        return;
    }
    const wifi_promiscuous_pkt_t *pkt = (const wifi_promiscuous_pkt_t *)buf;
    uint32_t n = (uint32_t)pkt->rx_ctrl.sig_len;
    if (n == 0u) {
        return;
    }
    uint16_t wire = (n > 0xFFFFu) ? (uint16_t)0xFFFFu : (uint16_t)n;
    size_t copy = n;
    bool truncated = false;
    if (copy > AKN_NET_ATTACK_RX_FRAME_MAX) {
        copy = AKN_NET_ATTACK_RX_FRAME_MAX;
        truncated = true;
    }
    s_rx_stage.timestamp_us = (uint64_t)esp_timer_get_time();
    s_rx_stage.len = (uint16_t)copy;
    s_rx_stage.wire_len = wire;
    s_rx_stage.rssi = (int8_t)pkt->rx_ctrl.rssi;
    s_rx_stage.channel = (uint8_t)pkt->rx_ctrl.channel;
    s_rx_stage.truncated = truncated;
    memcpy(s_rx_stage.data, pkt->payload, copy);
    if (xQueueSend(s_rx_queue, &s_rx_stage, 0) == pdTRUE) {
        s_rx_count++;
    }
}

static akn_err_t rx_queue_ensure(void)
{
    if (s_rx_queue != NULL) {
        return AKN_OK;
    }
    s_rx_queue = xQueueCreateWithCaps((UBaseType_t)AKN_NET_ATTACK_RX_QUEUE_LEN,
                                      (UBaseType_t)sizeof(akn_net_attack_rx_frame_t),
                                      (UBaseType_t)(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_rx_queue == NULL) {
        s_rx_queue = xQueueCreate((UBaseType_t)AKN_NET_ATTACK_RX_QUEUE_LEN,
                                  (UBaseType_t)sizeof(akn_net_attack_rx_frame_t));
    }
    return (s_rx_queue != NULL) ? AKN_OK : AKN_ERR_NO_MEM;
}

static void radio_down(void)
{
    if (!s_open) {
        return;
    }
    (void)esp_wifi_set_promiscuous(false);
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
    if (s_rx_queue != NULL) {
        xQueueReset(s_rx_queue);
    }
    s_open = false;
    s_monitor = false;
    s_channel = 0u;
}

akn_err_t akn_net_attack_open(uint8_t channel)
{
    if (channel < AKN_NET_ATTACK_CHANNEL_MIN || channel > AKN_NET_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        return akn_net_attack_set_channel(channel);
    }

    esp_err_t e = esp_event_loop_create_default();
    if (e != ESP_OK && e != ESP_ERR_INVALID_STATE) {
        return AKN_ERR_IO;
    }

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    e = esp_wifi_init(&cfg);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    /* Unassociated station interface: esp_wifi_80211_tx precondition is
     * STA/AP/APSTA (ADR-0069). No esp_wifi_connect(), no config written. */
    e = esp_wifi_set_mode(WIFI_MODE_STA);
    if (e != ESP_OK) {
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }
    e = esp_wifi_start();
    if (e != ESP_OK) {
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }
    (void)esp_wifi_set_promiscuous(false);
    akn_err_t qerr = rx_queue_ensure();
    if (qerr != AKN_OK) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        return qerr;
    }
    xQueueReset(s_rx_queue);
    const wifi_promiscuous_filter_t filter = {
        .filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA |
                       WIFI_PROMIS_FILTER_MASK_CTRL,
    };
    (void)esp_wifi_set_promiscuous_filter(&filter);
    (void)esp_wifi_set_promiscuous_rx_cb(promisc_cb);
    e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    if (e != ESP_OK) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }

    s_open = true;
    s_monitor = false;
    s_channel = channel;
    s_tx_ok = 0u;
    s_tx_err = 0u;
    s_rx_count = 0u;
    return AKN_OK;
}

void akn_net_attack_close(void)
{
    radio_down();
}

akn_err_t akn_net_attack_set_channel(uint8_t channel)
{
    if (channel < AKN_NET_ATTACK_CHANNEL_MIN || channel > AKN_NET_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    esp_err_t e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    s_channel = channel;
    return AKN_OK;
}

akn_err_t akn_net_attack_tx(const uint8_t *frame, size_t len)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > ATTACK_LEN) {
        return AKN_ERR_INVALID_ARG;
    }
    esp_err_t e = esp_wifi_80211_tx(ATTACK_IF, frame, (int)len, true);
    if (e != ESP_OK) {
        s_tx_err++;
        return AKN_ERR_IO;
    }
    s_tx_ok++;
    return AKN_OK;
}

akn_err_t akn_net_attack_monitor(int enable)
{
    if (!enable) {
        if (!s_open || !s_monitor) {
            return AKN_OK;
        }
        esp_err_t e = esp_wifi_set_promiscuous(false);
        if (e != ESP_OK) {
            return AKN_ERR_IO;
        }
        s_monitor = false;
        return AKN_OK;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (s_monitor) {
        return AKN_OK;
    }
    esp_err_t e = esp_wifi_set_promiscuous(true);
    if (e != ESP_OK) {
        return AKN_ERR_IO;
    }
    s_monitor = true;
    return AKN_OK;
}

bool akn_net_attack_rx_poll(akn_net_attack_rx_frame_t *out)
{
    if (out == NULL || !s_open || !s_monitor || s_rx_queue == NULL) {
        return false;
    }
    return xQueueReceive(s_rx_queue, out, 0) == pdTRUE;
}

void akn_net_attack_port_stats(akn_net_attack_port_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->open = s_open;
    out->monitor = s_monitor;
    out->channel = s_channel;
    out->tx_ok = s_tx_ok;
    out->tx_err = s_tx_err;
    out->rx_count = s_rx_count;
}
