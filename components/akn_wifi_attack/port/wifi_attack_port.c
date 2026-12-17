/*
 * wifi_attack_port.c — the ESP32-S3 Wi-Fi port for akn_wifi_attack (AKN-0001;
 * AKN-0006, ADR-0057). Target-only: it is the only code here that touches
 * esp_wifi, and it is not host-tested. It opens a bare radio lazily in
 * WIFI_MODE_NULL (no station, no AP, no association), tunes one channel,
 * sends built management frames with esp_wifi_80211_tx, toggles promiscuous
 * receive symmetrically, counts TX outcomes and always leaves the radio
 * stopped and deinitialised on close. The pure builder in dot11_mgmt.c and
 * the pure controller in deauth_ctrl.c own byte construction and scheduling;
 * this port owns the radio.
 */
#include "akn_wifi_attack_port.h"

#include <string.h>

#include "esp_event.h"
#include "esp_wifi.h"
#include "akn_wifi_attack.h"

#define DOT11_IF_STA   WIFI_IF_STA
#define DOT11_MAX_LEN  (int)DOT11_FRAME_MAX

static bool s_open;
static bool s_monitor;
static uint8_t s_channel;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;

/* Stop and deinitialise the radio; safe whether or not it is open. */
static void radio_down(void)
{
    if (!s_open) {
        return;
    }
    (void)esp_wifi_set_promiscuous(false);
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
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
    e = esp_wifi_set_mode(WIFI_MODE_NULL); /* no station, no AP, no association */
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
