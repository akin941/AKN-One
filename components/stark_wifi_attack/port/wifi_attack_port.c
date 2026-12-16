/*
 * wifi_attack_port.c — the ESP32-S3 Wi-Fi port for stark_wifi_attack (AKN-0001).
 * Target-only: it is the only code here that touches esp_wifi, and it is not
 * host-tested. It transmits a built management frame on WIFI_IF_STA and enters
 * / exits monitor mode by toggling promiscuous receive. The pure builder in
 * dot11_mgmt.c owns byte construction; this port owns the radio.
 */
#include "stark_wifi_attack.h"

#include <string.h>

#include "esp_event.h"
#include "esp_wifi.h"
#include "freertos/FreeRTOS.h"

#define DOT11_IF_STA   WIFI_IF_STA
#define DOT11_MAX_LEN  (int)DOT11_FRAME_MAX

static bool s_open;

/* Transmit one built frame on the station interface. len is a byte count, not a
 * length field: esp_wifi_80211_tx sends exactly these bytes. */
stark_err_t stark_wifi_attack_tx(const uint8_t *frame, size_t len)
{
    if (s_open == false || frame == NULL || len > DOT11_FRAME_MAX) {
        return STARK_ERR_INVALID_ARG;
    }
    esp_err_t e = esp_wifi_80211_tx(DOT11_IF_STA, frame, (int)len);
    return (e == ESP_OK) ? STARK_OK : STARK_ERR_IO;
}

/* Enter monitor mode: promiscuous receive on a bare radio (no station, no AP). */
stark_err_t stark_wifi_attack_monitor(int enable)
{
    if (!s_open && !enable) {
        return STARK_OK;
    }
    esp_err_t e = esp_wifi_set_promiscuous(enable ? 1 : 0);
    if (e != ESP_OK) {
        return STARK_ERR_IO;
    }
    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    e = esp_wifi_init(&cfg);
    if (e != ESP_OK) {
        return STARK_ERR_IO;
    }
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    e = esp_wifi_set_mode(WIFI_MODE_NULL); /* receive only, no association */
    if (e != ESP_OK) {
        (void)esp_wifi_deinit();
        return STARK_ERR_IO;
    }
    e = esp_wifi_start();
    if (e != ESP_OK) {
        (void)esp_wifi_deinit();
        return STARK_ERR_IO;
    }
    s_open = true;
    return STARK_OK;
}

/* Leave monitor mode and bring the radio down. Safe whether or not open. */
void stark_wifi_attack_monitor_exit(void)
{
    if (!s_open) {
        return;
    }
    (void)esp_wifi_set_promiscuous(false);
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
    s_open = false;
}
