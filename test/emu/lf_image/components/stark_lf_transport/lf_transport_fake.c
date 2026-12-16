/*
 * lf_transport_fake.c — test substitute for components/stark_lf_transport (STARK-1104,
 * ADR-0035): the read-only API answered by spec-derived tag captures and a modelled 1-Wire bus,
 * so stark_lf and the app run in the emulator with no coil. LF test image only
 * (test/emu/lf_image). Integration evidence only: nothing here couples to a tag, and its timing
 * and memory figures say nothing about the real front end.
 *
 * emu_lf_scene (a GDB poke, scripts/test_emu.py) picks what is in front of the module:
 *   0  nothing: no tag in the field, no device on the bus
 *   1  an EM4100 tag (test/fake/fake_lf_vectors.h, vector em_00)
 *   2  a HID Prox card (vector hid_00)
 *   3  a 1-Wire bus: a DS18B20 and a DS1990A (test/fake/fake_onewire_vectors.h codes 0 and 1),
 *      the DS18B20 reading +25.0625 C
 *   4  the 1-Wire line held low (no tag)
 *   5  the transport does not open
 * Every close logs `emu-lf: close opens=<n> closes=<n>`; the carrier logs `emu-lf: carrier
 * on` / `off`, so a scenario can show it is on only inside a read.
 */
#include "stark_lf_transport.h"

#include <stdio.h>
#include <string.h>

#include "fake_lf_vectors.h"
#include "fake_onewire.h"
#include "fake_onewire_vectors.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

volatile uint8_t emu_lf_scene;

enum { SCENE_EMPTY, SCENE_EM4100, SCENE_HID, SCENE_BUS, SCENE_STUCK, SCENE_OPEN_FAILS };

#define TAKE_GAP_MS 20u

static bool s_open;
static bool s_reader;
static uint32_t s_opens;
static uint32_t s_closes;
static size_t s_pos;
static fake_ow_t s_bus;
static uint8_t s_bus_scene = 0xFFu;

/* The bus as the current scene has it (rebuilt when the scene changes). */
static void bus_sync(void)
{
    uint8_t scene = emu_lf_scene;
    if (scene == s_bus_scene) {
        return;
    }
    s_bus_scene = scene;
    fake_ow_init(&s_bus);
    if (scene == SCENE_BUS) {
        s_bus.n = 2u;
        memcpy(s_bus.dev[0].rom, k_ow_roms[0], 8u);
        memcpy(s_bus.dev[1].rom, k_ow_roms[1], 8u);
        /* k_ow_sps: the +25.0625 C scratchpad at 12 bits (temperature 401 sixteenths). */
        for (size_t i = 0; i < FAKE_OW_SPS; i++) {
            if (k_ow_sps[i].c16 == 401 && k_ow_sps[i].resolution == 12u) {
                memcpy(s_bus.dev[0].scratch, k_ow_sps[i].sp, 9u);
            }
        }
    } else if (scene == SCENE_STUCK) {
        s_bus.stuck_low = true;
    }
}

stark_err_t stark_lf_transport_open(const stark_module_lease_t *lease)
{
    if (lease == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    if (s_open) {
        return STARK_ERR_BUSY;
    }
    if (emu_lf_scene == SCENE_OPEN_FAILS) {
        return STARK_ERR_IO;
    }
    s_opens++;
    s_open = true;
    return STARK_OK;
}

void stark_lf_transport_close(void)
{
    if (!s_open) {
        return;
    }
    stark_lf_transport_reader_stop();
    s_open = false;
    s_closes++;
    printf("emu-lf: close opens=%lu closes=%lu\n", (unsigned long)s_opens, (unsigned long)s_closes);
}

bool stark_lf_transport_line_idle_high(void)
{
    return s_open && emu_lf_scene != SCENE_STUCK;
}

stark_err_t stark_lf_transport_reader_start(void)
{
    if (!s_open) {
        return STARK_ERR_STATE;
    }
    if (s_reader) {
        return STARK_ERR_BUSY;
    }
    s_reader = true;
    s_pos = 0;
    printf("emu-lf: carrier on\n");
    return STARK_OK;
}

size_t stark_lf_transport_reader_take(stark_lf_edge_t *out, size_t max, uint32_t timeout_ms)
{
    if (!s_reader || out == NULL || max == 0u) {
        return 0u;
    }
    const lf_sym_t *sym = NULL;
    size_t n = 0;
    if (emu_lf_scene == SCENE_EM4100) {
        sym = k_lf_em_vecs[0].sym;
        n = k_lf_em_vecs[0].n;
    } else if (emu_lf_scene == SCENE_HID) {
        sym = k_lf_hid_vecs[0].sym;
        n = k_lf_hid_vecs[0].n;
    }
    vTaskDelay(pdMS_TO_TICKS(timeout_ms < TAKE_GAP_MS ? timeout_ms : TAKE_GAP_MS));
    if (sym == NULL || n == 0u) {
        return 0u; /* no tag: the field stays quiet */
    }
    size_t k = 0;
    while (k < max) {
        out[k++] = sym[s_pos];
        s_pos = (s_pos + 1u) % n;
    }
    return k;
}

void stark_lf_transport_reader_stop(void)
{
    if (s_reader) {
        s_reader = false;
        printf("emu-lf: carrier off\n");
    }
}

bool stark_lf_transport_ow_reset(void)
{
    if (!s_open) {
        return false;
    }
    bus_sync();
    return fake_ow_reset(&s_bus);
}

bool stark_lf_transport_ow_read_bit(void)
{
    return s_open ? fake_ow_read_bit(&s_bus) : true;
}

void stark_lf_transport_ow_write_bit(bool bit)
{
    if (s_open) {
        fake_ow_write_bit(&s_bus, bit);
    }
}
