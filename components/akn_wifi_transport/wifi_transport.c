/*
 * wifi_transport.c — the production Wi-Fi transport (AKN-1005, ADR-0027,
 * ADR-0028; AKN-0004, ADR-0052): the only esp_wifi caller. Promiscuous receive
 * into a bounded queue of full frames (up to 2346 octets, AKN_WIFI_FRAME_MAX);
 * the service drains it. Receive-only — there is no transmit path here
 * (ADR-0027 §3, ADR-0049). Opened lazily by the service, never at boot
 * (ADR-0028), so the unmodelled RF path is not exercised in the emulator; the
 * test image swaps this file for a fake. Target-only.
 *
 * Memory budget (ADR-0052): one static callback staging frame (~2.3 KiB
 * internal BSS) and a 4-slot RX queue (~9.5 KiB, allocated from PSRAM through
 * the caps allocator with an internal fallback). The service's capture ring
 * lives in its own extram_bss state.
 */
#include "akn_wifi_transport.h"

#include <string.h>

#include "esp_event.h"
#include "esp_heap_caps.h"
#include "esp_timer.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"
#include "freertos/idf_additions.h"
#include "freertos/queue.h"

_Static_assert(AKN_WIFI_RX_QUEUE_LEN * sizeof(akn_wifi_rx_frame_t) <=
                   AKN_WIFI_RX_QUEUE_BUDGET_BYTES,
               "RX queue exceeds ADR-0052's memory budget");

static QueueHandle_t s_queue;
static bool s_open;

/* Filled by promisc_cb in the Wi-Fi task context and copied by xQueueSend
 * before returning; the callback is not re-entered, so one staging frame
 * suffices and keeps its ~2.3 KiB off the Wi-Fi task's stack. */
static akn_wifi_rx_frame_t s_stage;

/* Runs in the Wi-Fi task context (not an ISR). Drops frames when the queue is
 * full — a survey tolerates loss; it never blocks the radio. */
static void promisc_cb(void *buf, wifi_promiscuous_pkt_type_t type)
{
    if (buf == NULL || s_queue == NULL) {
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
    uint32_t wire = (n > 0xFFFFu) ? 0xFFFFu : n;
    size_t copy = n;
    bool truncated = false;
    if (copy > AKN_WIFI_FRAME_MAX) {
        copy = AKN_WIFI_FRAME_MAX;
        truncated = true;
    }
    s_stage.timestamp_us = (uint64_t)esp_timer_get_time();
    s_stage.len = (uint16_t)copy;
    s_stage.wire_len = (uint16_t)wire;
    s_stage.rssi = (int8_t)pkt->rx_ctrl.rssi;
    s_stage.channel = (uint8_t)pkt->rx_ctrl.channel;
    s_stage.truncated = truncated;
    memcpy(s_stage.data, pkt->payload, copy);
    (void)xQueueSend(s_queue, &s_stage, 0);
}

akn_err_t akn_wifi_transport_open(void)
{
    if (s_open) {
        return AKN_OK;
    }
    if (s_queue == NULL) {
        s_queue = xQueueCreateWithCaps((UBaseType_t)AKN_WIFI_RX_QUEUE_LEN,
                                       (UBaseType_t)sizeof(akn_wifi_rx_frame_t),
                                       (UBaseType_t)(MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
        if (s_queue == NULL) {
            s_queue = xQueueCreate((UBaseType_t)AKN_WIFI_RX_QUEUE_LEN,
                                   (UBaseType_t)sizeof(akn_wifi_rx_frame_t));
        }
        if (s_queue == NULL) {
            return AKN_ERR_NO_MEM;
        }
    }
    /* esp_wifi needs the default event loop; tolerate one already created. */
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
    (void)esp_wifi_set_mode(WIFI_MODE_NULL); /* no station, no AP, no association */
    e = esp_wifi_start();
    if (e != ESP_OK) {
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }
    (void)esp_wifi_set_promiscuous(true);
    (void)esp_wifi_set_promiscuous_rx_cb(promisc_cb);
    (void)esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
    s_open = true;
    return AKN_OK;
}

void akn_wifi_transport_close(void)
{
    if (!s_open) {
        return;
    }
    (void)esp_wifi_set_promiscuous(false);
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
    s_open = false;
    if (s_queue != NULL) {
        xQueueReset(s_queue);
    }
    /* The queue stays allocated once created (bounded, ADR-0052). */
}

akn_err_t akn_wifi_transport_set_channel(uint8_t channel)
{
    if (channel < 1u || channel > 14u) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    esp_err_t e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    return (e == ESP_OK) ? AKN_OK : AKN_ERR_IO;
}

bool akn_wifi_transport_rx(akn_wifi_rx_frame_t *out, uint32_t timeout_ms)
{
    if (!s_open || s_queue == NULL || out == NULL) {
        return false;
    }
    return xQueueReceive(s_queue, out, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}
