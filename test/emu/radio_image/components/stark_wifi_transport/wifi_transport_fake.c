/*
 * wifi_transport_fake.c — test substitute for components/stark_wifi_transport
 * (STARK-1007, ADR-0032): the receive-only API answered by spec-derived 802.11
 * beacons instead of the SoC radio, so the service, the app and the event path run
 * in the emulator with no RF. Radio test image only (test/emu/radio_image).
 * Integration evidence only — nothing here is on an antenna, and its memory
 * figures say nothing about the real esp_wifi stack (ADR-0031 §6).
 *
 * emu_wifi_scene (a GDB poke, scripts/test_emu.py) picks the behaviour:
 *   0  silence (open succeeds, no frame arrives)
 *   1  one beacon per open
 *   2  a steady stream: beacons from four access points, one per poll
 *   3  the radio does not come up (open fails)
 * Every close logs `emu-wifi: close opens=<n> closes=<n>` so a scenario can see
 * that each open was paired with a close.
 */
#include "stark_wifi_transport.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

volatile uint8_t emu_wifi_scene;

enum { SCENE_SILENT = 0, SCENE_ONE = 1, SCENE_STREAM = 2, SCENE_OPEN_FAILS = 3 };

#define STREAM_APS    4u
#define STREAM_GAP_MS 20u

static bool s_open;
static bool s_delivered;
static uint32_t s_opens;
static uint32_t s_closes;
static uint32_t s_seq;

/* A beacon: SSID "Stark", DS channel 6, BSSID 00:11:22:33:44:55 (the host vector).
 * Bytes 15 and 21 (the last octet of SA and BSSID) and 51 (the DS channel) are
 * rewritten per access point in the stream scene. */
static const uint8_t k_beacon[] = {
    0x80, 0x00, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x11, 0x22,
    0x33, 0x44, 0x55, 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x10, 0x00, 0x00,
    0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x64, 0x00, 0x01, 0x00, 0x00, 0x05, 'S',
    't',  'a',  'r',  'k',  0x01, 0x04, 0x82, 0x84, 0x8b, 0x96, 0x03, 0x01, 0x06,
};
static const uint8_t k_stream_channel[STREAM_APS] = {1, 6, 11, 6};

stark_err_t stark_wifi_transport_open(void)
{
    if (emu_wifi_scene == SCENE_OPEN_FAILS) {
        return STARK_ERR_IO;
    }
    s_opens++;
    s_open = true;
    s_delivered = false;
    return STARK_OK;
}

void stark_wifi_transport_close(void)
{
    if (s_open) {
        s_closes++;
    }
    s_open = false;
    printf("emu-wifi: close opens=%lu closes=%lu\n", (unsigned long)s_opens,
           (unsigned long)s_closes);
}

stark_err_t stark_wifi_transport_set_channel(uint8_t channel)
{
    if (channel < 1u || channel > 14u) {
        return STARK_ERR_INVALID_ARG;
    }
    return s_open ? STARK_OK : STARK_ERR_STATE;
}

static size_t put_beacon(uint8_t *buf, size_t cap, uint8_t ap, uint8_t *channel)
{
    size_t n = sizeof k_beacon < cap ? sizeof k_beacon : cap;
    memcpy(buf, k_beacon, n);
    if (n > 51u) {
        buf[15] = (uint8_t)(0x55u + ap);
        buf[21] = (uint8_t)(0x55u + ap);
        buf[51] = k_stream_channel[ap];
    }
    *channel = k_stream_channel[ap];
    return n;
}

size_t stark_wifi_transport_rx(uint8_t *buf, size_t cap, int8_t *rssi, uint8_t *channel,
                               uint32_t timeout_ms)
{
    bool ok = s_open && buf != NULL && cap > 0u && rssi != NULL && channel != NULL;
    if (ok && emu_wifi_scene == SCENE_ONE && !s_delivered) {
        s_delivered = true;
        size_t n = sizeof k_beacon < cap ? sizeof k_beacon : cap;
        memcpy(buf, k_beacon, n);
        *rssi = -42;
        *channel = 6;
        return n;
    }
    if (ok && emu_wifi_scene == SCENE_STREAM) {
        vTaskDelay(pdMS_TO_TICKS(STREAM_GAP_MS));
        uint8_t ap = (uint8_t)(s_seq++ % STREAM_APS);
        *rssi = (int8_t)(-40 - (int)(ap * 7u));
        return put_beacon(buf, cap, ap, channel);
    }
    vTaskDelay(pdMS_TO_TICKS(timeout_ms)); /* mimic the real blocking wait on no frame */
    return 0u;
}
