/*
 * node_radio.c — ESP32-C3 Wi-Fi/raw-802.11 port (AKN-0029, ADR-0076).
 * The only esp_wifi caller in the node firmware: unassociated WIFI_MODE_STA
 * (never connects, writes no station config; ADR-0069), channel control,
 * esp_wifi_80211_tx of frames built by the shared pure dot11_mgmt.c, bounded
 * active scan and TX counters. No frame is sent at init.
 */
#include "node_radio.h"

#include <string.h>

#include "esp_event.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_wifi.h"

#include "akn_wifi_attack.h"
#include "node_proto.h"

static const char *TAG = "node_radio";

static bool s_open;
static uint8_t s_channel;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;

static akn_err_t radio_tune(uint8_t channel)
{
    if (channel < NODE_RADIO_CHANNEL_MIN || channel > NODE_RADIO_CHANNEL_MAX) {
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

akn_err_t node_radio_init(uint8_t channel)
{
    if (channel < NODE_RADIO_CHANNEL_MIN || channel > NODE_RADIO_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        return radio_tune(channel);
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
    e = esp_wifi_set_channel(channel, WIFI_SECOND_CHAN_NONE);
    if (e != ESP_OK) {
        (void)esp_wifi_stop();
        (void)esp_wifi_deinit();
        return AKN_ERR_IO;
    }
    s_open = true;
    s_channel = channel;
    s_tx_ok = 0u;
    s_tx_err = 0u;
    ESP_LOGI(TAG, "Wi-Fi STA (unassociated) up on channel %u; no TX at boot", (unsigned)channel);
    return AKN_OK;
}

akn_err_t node_radio_set_channel(uint8_t channel)
{
    return radio_tune(channel);
}

uint8_t node_radio_channel(void)
{
    return s_open ? s_channel : 0u;
}

akn_err_t node_radio_tx_frame(const uint8_t *frame, size_t len)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > DOT11_FRAME_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    esp_err_t e = esp_wifi_80211_tx(WIFI_IF_STA, frame, (int)len, true);
    if (e != ESP_OK) {
        s_tx_err++;
        return AKN_ERR_IO;
    }
    s_tx_ok++;
    return AKN_OK;
}

akn_err_t node_radio_send_deauth(const uint8_t bssid[6], const uint8_t client[6], bool broadcast,
                                 uint8_t channel, uint8_t reason)
{
    if (bssid == NULL || (!broadcast && client == NULL)) {
        return AKN_ERR_INVALID_ARG;
    }
    dot11_mac_t bssid_m;
    dot11_mac_t client_m;
    memcpy(bssid_m.a, bssid, DOT11_ADDR_LEN);
    if (client != NULL) {
        memcpy(client_m.a, client, DOT11_ADDR_LEN);
    } else {
        memset(client_m.a, 0, DOT11_ADDR_LEN);
    }
    const dot11_mac_t *dst = broadcast ? NULL : &client_m;
    uint8_t frame[DOT11_FRAME_MAX];
    size_t n = dot11_mgmt_build(DOT11_MGMT_DEAUTH, dst, &bssid_m, &bssid_m, reason, NULL, frame,
                                sizeof frame);
    if (n < DOT11_HDR_LEN + DOT11_BODY_CODE_LEN || n > sizeof frame) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = radio_tune(channel);
    if (err != AKN_OK) {
        return err;
    }
    return node_radio_tx_frame(frame, n);
}

akn_err_t node_radio_send_beacon(const uint8_t bssid[6], const uint8_t *ssid, uint8_t ssid_len,
                                 uint8_t channel, uint16_t interval_tu)
{
    if (bssid == NULL || (ssid == NULL && ssid_len > 0u) || ssid_len > DOT11_SSID_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    dot11_mac_t bssid_m;
    memcpy(bssid_m.a, bssid, DOT11_ADDR_LEN);
    uint8_t frame[DOT11_FRAME_MAX];
    uint64_t ts = (uint64_t)esp_timer_get_time();
    size_t n = dot11_beacon_build(&bssid_m, ssid, ssid_len, channel, interval_tu,
                                  (uint16_t)DOT11_CAP_ESS, ts, frame, sizeof frame);
    if (n < DOT11_HDR_LEN + DOT11_BEACON_FIXED_LEN || n > sizeof frame) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = radio_tune(channel);
    if (err != AKN_OK) {
        return err;
    }
    return node_radio_tx_frame(frame, n);
}

akn_err_t node_radio_scan(node_radio_ap_t *out, size_t max_aps, size_t *out_count)
{
    if (out == NULL || out_count == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    *out_count = 0u;
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (max_aps == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t cap = max_aps;
    if (cap > NODE_RADIO_MAX_SCAN_APS) {
        cap = NODE_RADIO_MAX_SCAN_APS;
    }

    wifi_scan_config_t sc;
    memset(&sc, 0, sizeof(sc));
    sc.scan_type = WIFI_SCAN_TYPE_ACTIVE;
    /* 20..120 ms per channel keeps a full 13-channel scan under the 3 s bound. */
    sc.scan_time.active.min = 20u;
    sc.scan_time.active.max = 120u;
    sc.show_hidden = false;

    esp_err_t e = esp_wifi_scan_start(&sc, true);
    if (e != ESP_OK) {
        ESP_LOGW(TAG, "scan start failed (%d)", (int)e);
        return AKN_ERR_IO;
    }

    uint16_t num = 0u;
    if (esp_wifi_scan_get_ap_num(&num) != ESP_OK) {
        (void)esp_wifi_clear_ap_list();
        return AKN_ERR_IO;
    }
    if (num == 0u) {
        (void)esp_wifi_clear_ap_list();
        (void)esp_wifi_set_channel(s_channel, WIFI_SECOND_CHAN_NONE);
        return AKN_OK;
    }
    uint16_t n = num;
    if ((size_t)n > cap) {
        n = (uint16_t)cap;
    }
    wifi_ap_record_t recs[NODE_RADIO_MAX_SCAN_APS];
    memset(recs, 0, sizeof(recs));
    if (esp_wifi_scan_get_ap_records(&n, recs) != ESP_OK) {
        (void)esp_wifi_clear_ap_list();
        (void)esp_wifi_set_channel(s_channel, WIFI_SECOND_CHAN_NONE);
        return AKN_ERR_IO;
    }
    size_t count = (size_t)n;
    if (count > cap) {
        count = cap;
    }
    for (size_t i = 0; i < count; i++) {
        node_radio_ap_t *ap = &out[i];
        memset(ap, 0, sizeof(*ap));
        memcpy(ap->bssid, recs[i].bssid, 6u);
        uint8_t ch = recs[i].primary;
        if (ch < NODE_RADIO_CHANNEL_MIN || ch > NODE_RADIO_CHANNEL_MAX) {
            ch = s_channel;
        }
        ap->channel = ch;
        ap->rssi = recs[i].rssi;
        ap->flags = (recs[i].authmode != WIFI_AUTH_OPEN) ? NODE_SCAN_FLAG_PRIVACY : 0u;
        uint8_t len = 0u;
        while (len < NODE_RADIO_SSID_MAX && recs[i].ssid[len] != 0u) {
            ap->ssid[len] = recs[i].ssid[len];
            len++;
        }
        ap->ssid_len = len;
    }
    *out_count = count;
    /* Scan hops channels internally; make sure the control channel is restored. */
    (void)esp_wifi_set_channel(s_channel, WIFI_SECOND_CHAN_NONE);
    return AKN_OK;
}

void node_radio_stats(node_radio_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->tx_ok = s_tx_ok;
    out->tx_err = s_tx_err;
    out->channel = s_channel;
}
