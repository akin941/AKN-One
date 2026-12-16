/*
 * ble_transport_fake.c — test substitute for components/stark_ble_transport
 * (STARK-1007, ADR-0032): the receive-only API answered by spec-derived
 * advertising reports instead of NimBLE, so the service, the app and the event
 * path run in the emulator with no BT controller (esp-emu does not model it,
 * ADR-0031 §6). Radio test image only. Integration evidence only; its memory
 * figures say nothing about the real controller.
 *
 * emu_ble_scene (a GDB poke):
 *   0  silence      1  one advert per open
 *   2  a steady stream from three advertisers, one per poll
 *   3  the controller does not come up (open fails)
 * Every close logs `emu-ble: close opens=<n> closes=<n>`.
 */
#include "stark_ble_transport.h"

#include <stdio.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

volatile uint8_t emu_ble_scene;

enum { SCENE_SILENT = 0, SCENE_ONE = 1, SCENE_STREAM = 2, SCENE_OPEN_FAILS = 3 };

#define STREAM_DEVS   3u
#define STREAM_GAP_MS 20u

static bool s_want;
static bool s_delivered;
static uint32_t s_opens;
static uint32_t s_closes;
static uint32_t s_seq;

static const uint8_t k_addr[6] = {0x00, 0x11, 0x22, 0x33, 0x44, 0x55};
/* AD payload: Flags + Complete Local Name "Stark". */
static const uint8_t k_ad[] = {0x02, 0x01, 0x06, 0x06, 0x09, 'S', 't', 'a', 'r', 'k'};

stark_err_t stark_ble_transport_open(void)
{
    if (emu_ble_scene == SCENE_OPEN_FAILS) {
        return STARK_ERR_IO;
    }
    s_opens++;
    s_want = true;
    s_delivered = false;
    return STARK_OK;
}

void stark_ble_transport_close(void)
{
    if (s_want) {
        s_closes++;
    }
    s_want = false;
    printf("emu-ble: close opens=%lu closes=%lu\n", (unsigned long)s_opens,
           (unsigned long)s_closes);
}

static bool put_report(uint8_t *ad_buf, size_t cap, size_t *ad_len, uint8_t addr_out[6],
                       uint8_t *addr_type, int8_t *rssi, uint8_t dev)
{
    size_t n = sizeof k_ad < cap ? sizeof k_ad : cap;
    memcpy(ad_buf, k_ad, n);
    memcpy(addr_out, k_addr, 6);
    addr_out[5] = (uint8_t)(k_addr[5] + dev);
    *ad_len = n;
    *addr_type = 1; /* random */
    *rssi = (int8_t)(-55 - (int)(dev * 5u));
    return true;
}

bool stark_ble_transport_rx(uint8_t *ad_buf, size_t cap, size_t *ad_len, uint8_t addr_out[6],
                            uint8_t *addr_type, int8_t *rssi, uint32_t timeout_ms)
{
    bool ok = s_want && ad_buf != NULL && cap > 0u && ad_len != NULL && addr_out != NULL &&
              addr_type != NULL && rssi != NULL;
    if (ok && emu_ble_scene == SCENE_ONE && !s_delivered) {
        s_delivered = true;
        return put_report(ad_buf, cap, ad_len, addr_out, addr_type, rssi, 0u);
    }
    if (ok && emu_ble_scene == SCENE_STREAM) {
        vTaskDelay(pdMS_TO_TICKS(STREAM_GAP_MS));
        return put_report(ad_buf, cap, ad_len, addr_out, addr_type, rssi,
                          (uint8_t)(s_seq++ % STREAM_DEVS));
    }
    vTaskDelay(pdMS_TO_TICKS(timeout_ms)); /* mimic the real blocking wait on no report */
    return false;
}
