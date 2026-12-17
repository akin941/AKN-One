/*
 * net_attack_port_fake.c — test substitute for the raw-L2 ARP attack port
 * (TASKS.md AKN-0022, ADR-0071; radio test image only). Same API without
 * esp_wifi, 802.11 RF or promiscuous hardware: open tunes a recorded
 * channel, tx counts frames, monitor stages one canned victim -> gateway
 * data frame (defaults matching the app) for the RX/forward path, and close
 * logs the paired lifecycle with the TX counters. Integration evidence only:
 * no frame is on the air and no ARP cache is modified.
 */
#include "akn_net_attack_port.h"

#include <stdio.h>
#include <string.h>

#include "net_l2.h"

static bool s_open;
static bool s_monitor;
static uint8_t s_channel;
static uint32_t s_opens;
static uint32_t s_closes;
static uint32_t s_tx_ok;
static uint32_t s_tx_err;
static uint32_t s_rx_count;
static bool s_rx_delivered;

static void inject_rx(akn_net_attack_rx_frame_t *out)
{
    static const uint8_t k_gateway[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
    static const uint8_t k_victim[6] = {0xAA, 0xBB, 0xCC, 0xDD, 0xEE, 0x01};
    static const uint8_t k_payload[8] = {0x45, 0x00, 0x00, 0x14, 0, 0, 0, 0};
    uint8_t frame[64];
    size_t n =
        net_l2_build_data(true, false, k_gateway, k_victim, k_gateway, 0u, NET_L2_ETHERTYPE_IPV4,
                          k_payload, sizeof k_payload, frame, sizeof frame);
    if (n == 0u) {
        return;
    }
    memset(out, 0, sizeof(*out));
    out->len = (uint16_t)n;
    out->wire_len = (uint16_t)n;
    out->rssi = -40;
    out->channel = s_channel;
    memcpy(out->data, frame, n);
}

akn_err_t akn_net_attack_open(uint8_t channel)
{
    if (channel < AKN_NET_ATTACK_CHANNEL_MIN || channel > AKN_NET_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        s_open = true;
        s_opens++;
        s_monitor = false;
        s_tx_ok = 0u;
        s_tx_err = 0u;
        s_rx_count = 0u;
        s_rx_delivered = false;
    }
    s_channel = channel;
    printf("emu-arp: open ch=%u\n", (unsigned)channel);
    return AKN_OK;
}

void akn_net_attack_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
    s_monitor = false;
    s_channel = 0u;
    printf("emu-arp: close opens=%lu closes=%lu tx=%lu err=%lu\n", (unsigned long)s_opens,
           (unsigned long)s_closes, (unsigned long)s_tx_ok, (unsigned long)s_tx_err);
}

akn_err_t akn_net_attack_set_channel(uint8_t channel)
{
    if (channel < AKN_NET_ATTACK_CHANNEL_MIN || channel > AKN_NET_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    s_channel = channel;
    return AKN_OK;
}

akn_err_t akn_net_attack_tx(const uint8_t *frame, size_t len)
{
    if (!s_open) {
        return AKN_ERR_STATE;
    }
    if (frame == NULL || len == 0u || len > AKN_NET_ATTACK_RX_FRAME_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    s_tx_ok++;
    return AKN_OK;
}

akn_err_t akn_net_attack_monitor(int enable)
{
    if (enable) {
        if (!s_open) {
            return AKN_ERR_STATE;
        }
        s_monitor = true;
        printf("emu-arp: monitor on\n");
    } else {
        s_monitor = false;
    }
    return AKN_OK;
}

bool akn_net_attack_rx_poll(akn_net_attack_rx_frame_t *out)
{
    if (out == NULL || !s_open || !s_monitor || s_rx_delivered) {
        return false;
    }
    inject_rx(out);
    s_rx_delivered = true;
    s_rx_count++;
    return true;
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
