/*
 * wifi_transport_fake.c — test substitute for components/akn_wifi_transport
 * (AKN-1007, ADR-0032; AKN-0004, ADR-0052): the receive-only API answered by
 * spec-derived 802.11 beacons instead of the SoC radio, so the service, the
 * app and the event path run in the emulator with no RF. Radio test image only
 * (test/emu/radio_image). Integration evidence only — nothing here is on an
 * antenna, and its memory figures say nothing about the real esp_wifi stack
 * (ADR-0031 §6).
 *
 * The steady-stream scene appends a vendor IE so each fake beacon exceeds the
 * old 128-byte truncation bound and exercises the full-frame capture path.
 *
 * emu_wifi_scene (a GDB poke, scripts/test_emu.py) picks the behaviour:
 *   0  silence (open succeeds, no frame arrives)
 *   1  one beacon per open
 *   2  a steady stream: beacons from four access points, one per poll
 *   3  the radio does not come up (open fails)
 * Every close logs `emu-wifi: close opens=<n> closes=<n>` so a scenario can see
 * that each open was paired with a close.
 */
#include "akn_wifi_transport.h"

#include <stdio.h>
#include <string.h>

#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

volatile uint8_t emu_wifi_scene;

enum { SCENE_SILENT = 0, SCENE_ONE = 1, SCENE_STREAM = 2, SCENE_OPEN_FAILS = 3 };

#define STREAM_APS      4u
#define STREAM_GAP_MS   20u
#define STREAM_TAIL_TAG 0xDDu /* vendor-specific IE */
#define STREAM_TAIL_LEN 100u

static bool s_open;
static bool s_delivered;
static uint32_t s_opens;
static uint32_t s_closes;
static uint32_t s_seq;

/* A beacon: SSID "LabAP", DS channel 6, BSSID 00:11:22:33:44:55 (the host
 * vector), RSN WPA2-PSK CCMP with PMF absent (AKN-0005). Bytes 15 and 21 (the
 * last octet of SA and BSSID) and 51 (the DS channel) are rewritten per access
 * point in the stream scene; AP 1 additionally carries a WPS vendor IE. */
static const uint8_t k_beacon[] = {
    0x80, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x11, 0x22,
    0x33, 0x44, 0x55, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x10, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x11, 0x00, 0x00, 0x05, 'L',
    'a',  'b',  'A',  'P',  0x01, 0x04, 0x82, 0x84, 0x8b, 0x96, 0x03, 0x01, 0x06,
    48,   20,   0x01, 0x00, 0x00, 0x0F, 0xAC, 0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC,
    0x04, 0x01, 0x00, 0x00, 0x0F, 0xAC, 0x02, 0x00, 0x00,
};

/* WPS vendor IE (version 1.0, state configured, not locked): AP 1 advertises it. */
static const uint8_t k_wps_ie[] = {
    221, 19, 0x00, 0x50, 0xF2, 0x04,
    0x10, 0x4A, 0x00, 0x01, 0x10,
    0x10, 0x44, 0x00, 0x01, 0x02,
    0x10, 0x57, 0x00, 0x01, 0x00,
};
static const uint8_t k_stream_channel[STREAM_APS] = {1, 6, 11, 6};

akn_err_t akn_wifi_transport_open(void)
{
    if (emu_wifi_scene == SCENE_OPEN_FAILS) {
        return AKN_ERR_IO;
    }
    s_opens++;
    s_open = true;
    s_delivered = false;
    return AKN_OK;
}

void akn_wifi_transport_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
    printf("emu-wifi: close opens=%lu closes=%lu\n", (unsigned long)s_opens,
           (unsigned long)s_closes);
}

akn_err_t akn_wifi_transport_set_channel(uint8_t channel)
{
    if (channel < 1u || channel > 14u) {
        return AKN_ERR_INVALID_ARG;
    }
    return s_open ? AKN_OK : AKN_ERR_STATE;
}

static size_t put_beacon(uint8_t *buf, size_t cap, uint8_t ap, uint8_t *channel, bool long_frame)
{
    size_t base = sizeof k_beacon;
    size_t n = base < cap ? base : cap;
    memcpy(buf, k_beacon, n);
    if (n > 51u) {
        buf[15] = (uint8_t)(0x55u + ap);
        buf[21] = (uint8_t)(0x55u + ap);
        buf[51] = k_stream_channel[ap];
    }
    if (ap == 1u && n + sizeof k_wps_ie <= cap) {
        memcpy(buf + n, k_wps_ie, sizeof k_wps_ie);
        n += sizeof k_wps_ie;
    }
    if (long_frame && cap - n >= 2u + STREAM_TAIL_LEN) {
        buf[n] = (uint8_t)STREAM_TAIL_TAG;
        buf[n + 1u] = (uint8_t)STREAM_TAIL_LEN;
        memset(buf + n + 2u, 0, STREAM_TAIL_LEN);
        n += 2u + STREAM_TAIL_LEN; /* valid beacon well over the old 128-byte bound */
    }
    *channel = k_stream_channel[ap];
    return n;
}

bool akn_wifi_transport_rx(akn_wifi_rx_frame_t *out, uint32_t timeout_ms)
{
    if (out == NULL) {
        return false;
    }
    bool ok = s_open;
    if (ok && emu_wifi_scene == SCENE_ONE && !s_delivered) {
        s_delivered = true;
        size_t n = put_beacon(out->data, AKN_WIFI_FRAME_MAX, 0, &out->channel, false);
        out->len = (uint16_t)n;
        out->wire_len = (uint16_t)n;
        out->rssi = -42;
        out->truncated = false;
        out->timestamp_us = (uint64_t)esp_timer_get_time();
        return true;
    }
    if (ok && emu_wifi_scene == SCENE_STREAM) {
        vTaskDelay(pdMS_TO_TICKS(STREAM_GAP_MS));
        uint8_t ap = (uint8_t)(s_seq++ % STREAM_APS);
        size_t n = put_beacon(out->data, AKN_WIFI_FRAME_MAX, ap, &out->channel, true);
        out->len = (uint16_t)n;
        out->wire_len = (uint16_t)n;
        out->rssi = (int8_t)(-40 - (int)(ap * 7u));
        out->truncated = false;
        out->timestamp_us = (uint64_t)esp_timer_get_time();
        return true;
    }
    vTaskDelay(pdMS_TO_TICKS(timeout_ms)); /* mimic the real blocking wait on no frame */
    return false;
}
