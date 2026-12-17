/*
 * ui_port_wifi_attack.c — host UI test port: fake radio port and tick source
 * for the deauth app (ui_port_wifi_attack.h). Keeps the built frames the app
 * handed to the port so tests can check byte vectors; the app's clock comes
 * from akn_hal_now_us() and tests publish AKN_EVT_TICK themselves.
 */
#include "ui_port_wifi_attack.h"

#include <string.h>

#include "akn_wifi_attack.h"
#include "akn_wifi_attack_port.h"
#include "attack_tick.h"

static bool s_open;
static bool s_monitor;
static bool s_tick_running;
static uint8_t s_channel;
static unsigned s_opens;
static unsigned s_closes;
static akn_err_t s_fail_open;
static akn_err_t s_fail_tx;
static unsigned s_tx_count;
static size_t s_last_len;
static uint8_t s_last_frame[DOT11_FRAME_MAX];

void ui_port_wifi_attack_reset(void)
{
    s_open = false;
    s_monitor = false;
    s_tick_running = false;
    s_channel = 0u;
    s_opens = 0u;
    s_closes = 0u;
    s_fail_open = AKN_OK;
    s_fail_tx = AKN_OK;
    s_tx_count = 0u;
    s_last_len = 0u;
    memset(s_last_frame, 0, sizeof s_last_frame);
}

void ui_port_wifi_attack_fail_open(akn_err_t err)
{
    s_fail_open = err;
}

void ui_port_wifi_attack_fail_tx(akn_err_t err)
{
    s_fail_tx = err;
}

unsigned ui_port_wifi_attack_opens(void)
{
    return s_opens;
}

unsigned ui_port_wifi_attack_closes(void)
{
    return s_closes;
}

uint8_t ui_port_wifi_attack_channel(void)
{
    return s_channel;
}

bool ui_port_wifi_attack_is_open(void)
{
    return s_open;
}

bool ui_port_wifi_attack_tick_running(void)
{
    return s_tick_running;
}

unsigned ui_port_wifi_attack_tx_count(void)
{
    return s_tx_count;
}

size_t ui_port_wifi_attack_last_len(void)
{
    return s_last_len;
}

const uint8_t *ui_port_wifi_attack_last_frame(void)
{
    return s_last_frame;
}

akn_err_t akn_wifi_attack_open(uint8_t channel)
{
    if (channel < AKN_WIFI_ATTACK_CHANNEL_MIN || channel > AKN_WIFI_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_fail_open != AKN_OK) {
        return s_fail_open;
    }
    if (!s_open) {
        s_opens++;
    }
    s_open = true;
    s_monitor = false;
    s_channel = channel;
    s_tx_count = 0u;
    s_last_len = 0u;
    memset(s_last_frame, 0, sizeof s_last_frame);
    return AKN_OK;
}

void akn_wifi_attack_close(void)
{
    s_closes++;
    s_open = false;
    s_monitor = false;
    s_channel = 0u;
}

akn_err_t akn_wifi_attack_set_channel(uint8_t channel)
{
    if (channel < AKN_WIFI_ATTACK_CHANNEL_MIN || channel > AKN_WIFI_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    s_channel = channel;
    return AKN_OK;
}

akn_err_t akn_wifi_attack_tx(const uint8_t *frame, size_t len)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > DOT11_FRAME_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_fail_tx != AKN_OK) {
        return s_fail_tx;
    }
    memcpy(s_last_frame, frame, len);
    s_last_len = len;
    s_tx_count++;
    return AKN_OK;
}

akn_err_t akn_wifi_attack_monitor(int enable)
{
    if (enable) {
        if (!s_open) {
            return AKN_ERR_STATE;
        }
        s_monitor = true;
    } else {
        s_monitor = false;
    }
    return AKN_OK;
}

void akn_wifi_attack_monitor_exit(void)
{
    akn_wifi_attack_close();
}

void akn_wifi_attack_port_stats(akn_wifi_attack_port_stats_t *out)
{
    if (out == NULL) {
        return;
    }
    out->open = s_open;
    out->monitor = s_monitor;
    out->channel = s_channel;
    out->tx_ok = s_tx_count;
    out->tx_err = 0u;
}

akn_err_t attack_tick_start(void)
{
    s_tick_running = true;
    return AKN_OK;
}

void attack_tick_stop(void)
{
    s_tick_running = false;
}

/* Tick source stubs for the Wi-Fi Beacon/Probe app (AKN-0007). The same fake
 * tick flag serves both apps; each UI test binary links only one of them. */
akn_err_t beacon_tick_start(void)
{
    s_tick_running = true;
    return AKN_OK;
}

void beacon_tick_stop(void)
{
    s_tick_running = false;
}
