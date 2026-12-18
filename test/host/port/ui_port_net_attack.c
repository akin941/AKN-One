/*
 * ui_port_net_attack.c — host UI test port: fake raw-L2 ARP attack port and
 * arp_tick stubs (ui_port_net_attack.h, TASKS.md AKN-0022). No radio.
 */
#include "ui_port_net_attack.h"

#include <string.h>

#include "akn_net_attack_port.h"
#include "arp_tick.h"

#define MAX_FRAMES 64
#define FRAME_CAP  512
#define RXQ_LEN    8

static bool s_open;
static bool s_monitor;
static bool s_tick_running;
static uint8_t s_channel;
static unsigned s_opens;
static unsigned s_closes;
static akn_err_t s_fail_open;
static akn_err_t s_fail_tx;
static unsigned s_tx_count;
static unsigned s_tx_errors;
static unsigned s_rx_count;
static size_t s_last_len;
static uint8_t s_last_frame[FRAME_CAP];
static uint8_t s_frames[MAX_FRAMES][FRAME_CAP];
static size_t s_frame_len[MAX_FRAMES];
static unsigned s_frame_count;

static akn_net_attack_rx_frame_t s_rxq[RXQ_LEN];
static unsigned s_rx_head;
static unsigned s_rx_queued;

void ui_port_net_attack_reset(void)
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
    s_tx_errors = 0u;
    s_rx_count = 0u;
    s_last_len = 0u;
    memset(s_last_frame, 0, sizeof s_last_frame);
    s_frame_count = 0u;
    memset(s_frame_len, 0, sizeof s_frame_len);
    s_rx_head = 0u;
    s_rx_queued = 0u;
}

void ui_port_net_attack_fail_open(akn_err_t err)
{
    s_fail_open = err;
}

void ui_port_net_attack_fail_tx(akn_err_t err)
{
    s_fail_tx = err;
}

unsigned ui_port_net_attack_opens(void)
{
    return s_opens;
}

unsigned ui_port_net_attack_closes(void)
{
    return s_closes;
}

uint8_t ui_port_net_attack_channel(void)
{
    return s_channel;
}

bool ui_port_net_attack_is_open(void)
{
    return s_open;
}

bool ui_port_net_attack_monitor_on(void)
{
    return s_open && s_monitor;
}

bool ui_port_net_attack_tick_running(void)
{
    return s_tick_running;
}

unsigned ui_port_net_attack_tx_count(void)
{
    return s_tx_count;
}

unsigned ui_port_net_attack_tx_errors(void)
{
    return s_tx_errors;
}

unsigned ui_port_net_attack_frames(void)
{
    return s_frame_count;
}

size_t ui_port_net_attack_frame(unsigned idx, const uint8_t **frame)
{
    if (idx >= s_frame_count) {
        return 0u;
    }
    if (frame != NULL) {
        *frame = s_frames[idx];
    }
    return s_frame_len[idx];
}

void ui_port_net_attack_clear_frames(void)
{
    s_frame_count = 0u;
    s_tx_count = 0u;
    s_tx_errors = 0u;
    s_last_len = 0u;
}

size_t ui_port_net_attack_last_len(void)
{
    return s_last_len;
}

const uint8_t *ui_port_net_attack_last_frame(void)
{
    return s_last_frame;
}

void ui_port_net_attack_rx_clear(void)
{
    s_rx_head = 0u;
    s_rx_queued = 0u;
}

void ui_port_net_attack_rx_push(const uint8_t *frame, size_t len)
{
    if (frame == NULL || len == 0u || len > AKN_NET_ATTACK_RX_FRAME_MAX || s_rx_queued >= RXQ_LEN) {
        return;
    }
    unsigned idx = (s_rx_head + s_rx_queued) % RXQ_LEN;
    akn_net_attack_rx_frame_t *f = &s_rxq[idx];
    memset(f, 0, sizeof(*f));
    f->len = (uint16_t)len;
    f->wire_len = (uint16_t)len;
    f->channel = s_channel;
    memcpy(f->data, frame, len);
    s_rx_queued++;
}

/* ---- port API ---------------------------------------------------------------------------- */

akn_err_t akn_net_attack_open(uint8_t channel)
{
    if (channel < AKN_NET_ATTACK_CHANNEL_MIN || channel > AKN_NET_ATTACK_CHANNEL_MAX) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_fail_open != AKN_OK) {
        akn_err_t e = s_fail_open;
        s_fail_open = AKN_OK;
        return e;
    }
    if (!s_open) {
        s_open = true;
        s_opens++;
        s_monitor = false;
        s_tx_count = 0u;
        s_tx_errors = 0u;
        s_rx_count = 0u;
        s_frame_count = 0u;
        s_last_len = 0u;
        ui_port_net_attack_rx_clear();
    }
    s_channel = channel;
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
    if (s_fail_tx != AKN_OK) {
        s_tx_errors++;
        return s_fail_tx;
    }
    s_tx_count++;
    if (len <= FRAME_CAP) {
        memcpy(s_last_frame, frame, len);
        s_last_len = len;
        if (s_frame_count < MAX_FRAMES) {
            memcpy(s_frames[s_frame_count], frame, len);
            s_frame_len[s_frame_count] = len;
            s_frame_count++;
        }
    }
    return AKN_OK;
}

akn_err_t akn_net_attack_monitor(int enable)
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

bool akn_net_attack_rx_poll(akn_net_attack_rx_frame_t *out)
{
    if (out == NULL || !s_open || !s_monitor || s_rx_queued == 0u) {
        return false;
    }
    *out = s_rxq[s_rx_head];
    s_rx_head = (s_rx_head + 1u) % RXQ_LEN;
    s_rx_queued--;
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
    out->tx_ok = s_tx_count;
    out->tx_err = s_tx_errors;
    out->rx_count = s_rx_count;
}

/* ---- arp_tick stubs ---------------------------------------------------------------------- */

akn_err_t arp_tick_start(void)
{
    s_tick_running = true;
    return AKN_OK;
}

void arp_tick_stop(void)
{
    s_tick_running = false;
}

/* ---- dnsdhcp_tick stubs ------------------------------------------------------------------ */

akn_err_t dnsdhcp_tick_start(void)
{
    s_tick_running = true;
    return AKN_OK;
}

void dnsdhcp_tick_stop(void)
{
    s_tick_running = false;
}
