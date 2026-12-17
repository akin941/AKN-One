/*
 * wifi_attack_port.c — the ESP32-S3 Wi-Fi port for akn_wifi_attack (AKN-0001;
 * AKN-0006, ADR-0057; AKN-0025, ADR-0069). Target-only: it is the only code
 * here that touches esp_wifi, and it is not host-tested. It opens a bare
 * radio lazily in WIFI_MODE_STA as an unassociated station interface (no
 * connection, never calls esp_wifi_connect, writes no station config; RAM
 * storage only): esp_wifi_80211_tx requires STA/AP/APSTA mode (ADR-0069).
 * It tunes one channel, sends built management frames with
 * esp_wifi_80211_tx, toggles promiscuous receive symmetrically, counts TX
 * outcomes and always leaves the radio stopped and deinitialised on close.
 * The pure builder in dot11_mgmt.c and the pure controller in deauth_ctrl.c
 * own byte construction and scheduling; this port owns the radio.
 */
#include "akn_wifi_attack_port.h"

#include <string.h>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"
#include "akn_wifi_attack.h"

#define DOT11_IF_STA   WIFI_IF_STA
#define DOT11_MAX_LEN  (int)DOT11_FRAME_MAX

static bool s_open;
static bool s_monitor;
static uint8_t s_channel;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;

/* Bounded RX queue for monitor capture (AKN-0009). The staging frame is
 * copied into the queue inside the Wi-Fi task callback; the queue itself is
 * allocated from PSRAM with an internal-RAM fallback (as the RX transport). */
static QueueHandle_t s_rx_queue;
static akn_wifi_attack_rx_frame_t s_rx_stage;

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
    if (copy > AKN_WIFI_ATTACK_RX_FRAME_MAX) {
        copy = AKN_WIFI_ATTACK_RX_FRAME_MAX;
        truncated = true;
    }
    s_rx_stage.timestamp_us = (uint64_t)esp_timer_get_time();
    s_rx_stage.len = (uint16_t)copy;
    s_rx_stage.wire_len = wire;
    s_rx_stage.rssi = (int8_t)pkt->rx_ctrl.rssi;
    s_rx_stage.channel = (uint8_t)pkt->rx_ctrl.channel;
    s_rx_stage.truncated = truncated;
    memcpy(s_rx_stage.data, pkt->payload, copy);
    (void)xQueueSend(s_rx_queue, &s_rx_stage, 0);
}

static akn_err_t rx_queue_ensure(void)
{
    if (s_rx_queue != NULL) {
        return AKN_OK;
    }
    s_rx_queue = xQueueCreateWithCaps((UBaseType_t)AKN_WIFI_ATTACK_RX_QUEUE_LEN,
                                      (UBaseType_t)sizeof(akn_wifi_attack_rx_frame_t),
                                      (UBaseType_t)(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (s_rx_queue == NULL) {
        s_rx_queue = xQueueCreate((UBaseType_t)AKN_WIFI_ATTACK_RX_QUEUE_LEN,
                                  (UBaseType_t)sizeof(akn_wifi_attack_rx_frame_t));
    }
    return (s_rx_queue != NULL) ? AKN_OK : AKN_ERR_NO_MEM;
}

/* Stop and deinitialise the radio; safe whether or not it is open. */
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

akn_err_t akn_wifi_attack_open(uint8_t channel)
{
    if (channel < AKN_WIFI_ATTACK_CHANNEL_MIN || channel > AKN_WIFI_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        return akn_wifi_attack_set_channel(channel);
    }

    /* esp_wifi needs the default event loop; tolerate one already created
     * (the receive transport may have brought it up earlier). */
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
    return AKN_OK;
}

void akn_wifi_attack_close(void)
{
    radio_down();
}

akn_err_t akn_wifi_attack_set_channel(uint8_t channel)
{
    if (channel < AKN_WIFI_ATTACK_CHANNEL_MIN || channel > AKN_WIFI_ATTACK_CHANNEL_MAX) {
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

/* Transmit one built frame on the station interface. len is a byte count, not
 * a length field: esp_wifi_80211_tx sends exactly these bytes. */
akn_err_t akn_wifi_attack_tx(const uint8_t *frame, size_t len)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > DOT11_FRAME_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    esp_err_t e = esp_wifi_80211_tx(DOT11_IF_STA, frame, (int)len, true);
    if (e != ESP_OK) {
        s_tx_err++;
        return AKN_ERR_IO;
    }
    s_tx_ok++;
    return AKN_OK;
}

/* Toggle promiscuous receive on the open radio; symmetric on close. */
akn_err_t akn_wifi_attack_monitor(int enable)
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

void akn_wifi_attack_monitor_exit(void)
{
    radio_down();
}

bool akn_wifi_attack_rx_poll(akn_wifi_attack_rx_frame_t *out)
{
    if (out == NULL || !s_open || !s_monitor || s_rx_queue == NULL) {
        return false;
    }
    return xQueueReceive(s_rx_queue, out, 0) == pdTRUE;
}

void akn_wifi_attack_port_stats(akn_wifi_attack_port_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->open = s_open;
    out->monitor = s_monitor;
    out->channel = s_channel;
    out->tx_ok = s_tx_ok;
    out->tx_err = s_tx_err;
}
