/*
 * lf_transport_hw.c — the LF lab module over ESP-IDF (akn_lf_transport.h, AKN-1104):
 * the carrier through akn_hal's LEDC square wave, the envelope through an RMT receive
 * channel, the 1-Wire slots through akn_hal's open-drain slot. Target-only, and exercised
 * only on hardware (V1): esp-emu has no coil, and the LF test image replaces this component.
 *
 * NOTE: no GPIO number appears here. The pins come from the lease, which got them from
 * akn_board. The 1-Wire timings are Maxim's standard-speed recommendations (reset 480 us low,
 * presence sampled at 70 us; write 1 = 6 us low, write 0 = 60 us low; read sampled at 15 us);
 * whether this board's line needs other values is a bring-up check.
 */
#include "driver/rmt_rx.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "akn_hal.h"
#include "akn_lf_transport.h"

#define CARRIER_CHANNEL 3u       /* LEDC allocation: akn_hal.h */
#define RESOLUTION_HZ   1000000u /* 1 tick = 1 us */
#define RX_SYMBOLS      64u
#define GLITCH_NS       3000u    /* shorter than a quarter of fc/8's half period: noise */
#define IDLE_NS         5000000u /* 5 ms without an edge: no tag in the field */
#define EDGE_MAX_US     1000000

static akn_module_lease_t s_lease;
static bool s_open;
static int s_ow = -1;      /* MOD_CS: 1-Wire */
static int s_carrier = -1; /* MOD_IRQ0 */
static int s_env = -1;     /* MOD_IRQ1 */

static rmt_channel_handle_t s_rx;
static bool s_rx_on;
static rmt_symbol_word_t s_rx_buf[RX_SYMBOLS];
static const rmt_receive_config_t k_rx_cfg = {
    .signal_range_min_ns = GLITCH_NS,
    .signal_range_max_ns = IDLE_NS,
};
static StaticQueue_t s_queue_buf;
static uint8_t s_queue_storage[2 * sizeof(uint16_t)];
static QueueHandle_t s_queue;

static bool on_recv_done(rmt_channel_handle_t chan, const rmt_rx_done_event_data_t *edata,
                         void *ctx)
{
    (void)chan;
    (void)ctx;
    uint16_t n = (uint16_t)edata->num_symbols;
    BaseType_t woken = pdFALSE;
    (void)xQueueSendFromISR(s_queue, &n, &woken);
    return woken == pdTRUE;
}

akn_err_t akn_lf_transport_open(const akn_module_lease_t *lease)
{
    if (lease == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_open) {
        return AKN_ERR_BUSY;
    }
    int cs;
    int irq0;
    int irq1;
    akn_err_t err = akn_module_lease_pins(lease, &cs, &irq0, &irq1);
    if (err != AKN_OK) {
        return err;
    }
    if (cs < 0 || irq0 < 0 || irq1 < 0) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    err = akn_hal_od_config(cs);
    if (err != AKN_OK) {
        return err;
    }
    if (s_queue == NULL) {
        s_queue = xQueueCreateStatic(2, sizeof(uint16_t), s_queue_storage, &s_queue_buf);
    }
    s_lease = *lease;
    s_ow = cs;
    s_carrier = irq0;
    s_env = irq1;
    s_open = true;
    return AKN_OK;
}

void akn_lf_transport_close(void)
{
    if (!s_open) {
        return;
    }
    akn_lf_transport_reader_stop();
    (void)akn_hal_gpio_hiz(s_ow);
    s_open = false;
    s_ow = s_carrier = s_env = -1;
}

bool akn_lf_transport_line_idle_high(void)
{
    return s_open && akn_module_lease_valid(&s_lease) && akn_hal_gpio_read(s_ow);
}

akn_err_t akn_lf_transport_reader_start(void)
{
    if (!s_open || !akn_module_lease_valid(&s_lease)) {
        return AKN_ERR_STATE;
    }
    if (s_rx_on) {
        return AKN_ERR_BUSY;
    }
    const rmt_rx_channel_config_t cfg = {
        .gpio_num = s_env,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = RESOLUTION_HZ,
        .mem_block_symbols = RX_SYMBOLS,
    };
    const rmt_rx_event_callbacks_t cbs = {.on_recv_done = on_recv_done};
    if (rmt_new_rx_channel(&cfg, &s_rx) != ESP_OK) {
        s_rx = NULL;
        return AKN_ERR_IO;
    }
    if (rmt_rx_register_event_callbacks(s_rx, &cbs, NULL) != ESP_OK || rmt_enable(s_rx) != ESP_OK) {
        (void)rmt_del_channel(s_rx);
        s_rx = NULL;
        return AKN_ERR_IO;
    }
    akn_err_t err = akn_hal_pwm_square(s_carrier, AKN_LF_CARRIER_HZ, CARRIER_CHANNEL);
    if (err != AKN_OK) {
        (void)rmt_disable(s_rx);
        (void)rmt_del_channel(s_rx);
        s_rx = NULL;
        return err;
    }
    (void)xQueueReset(s_queue);
    s_rx_on = true;
    if (rmt_receive(s_rx, s_rx_buf, sizeof s_rx_buf, &k_rx_cfg) != ESP_OK) {
        akn_lf_transport_reader_stop();
        return AKN_ERR_IO;
    }
    return AKN_OK;
}

static bool put(akn_lf_edge_t *out, size_t max, size_t *n, uint32_t level, uint32_t ticks)
{
    if (ticks == 0u) {
        return true; /* the end marker's empty half */
    }
    if (*n >= max) {
        return false;
    }
    akn_lf_edge_t us = ticks > (uint32_t)EDGE_MAX_US ? EDGE_MAX_US : (akn_lf_edge_t)ticks;
    out[(*n)++] = level != 0u ? us : -us;
    return true;
}

size_t akn_lf_transport_reader_take(akn_lf_edge_t *out, size_t max, uint32_t timeout_ms)
{
    uint16_t symbols = 0;
    if (!s_rx_on || out == NULL ||
        xQueueReceive(s_queue, &symbols, pdMS_TO_TICKS(timeout_ms)) != pdTRUE) {
        return 0;
    }
    size_t n = 0;
    for (uint16_t i = 0; i < symbols && i < RX_SYMBOLS; i++) {
        const rmt_symbol_word_t *w = &s_rx_buf[i];
        if (!put(out, max, &n, w->level0, w->duration0) ||
            !put(out, max, &n, w->level1, w->duration1)) {
            break;
        }
    }
    if (s_rx_on) {
        (void)rmt_receive(s_rx, s_rx_buf, sizeof s_rx_buf, &k_rx_cfg); /* re-arm */
    }
    return n;
}

void akn_lf_transport_reader_stop(void)
{
    if (s_rx_on) {
        s_rx_on = false;
        (void)akn_hal_pwm_stop((uint8_t)CARRIER_CHANNEL); /* idle low: no field */
        (void)akn_hal_gpio_hiz(s_carrier);
        (void)rmt_disable(s_rx);
        (void)rmt_del_channel(s_rx);
        s_rx = NULL;
    }
}

bool akn_lf_transport_ow_reset(void)
{
    if (!s_open || !akn_module_lease_valid(&s_lease)) {
        return false;
    }
    /* 480 us low, released; presence (low) sampled 70 us later; 410 us more for the slot. */
    bool line = akn_hal_od_slot(s_ow, 480u, 550u, 960u);
    return !line;
}

bool akn_lf_transport_ow_read_bit(void)
{
    if (!s_open) {
        return true;
    }
    return akn_hal_od_slot(s_ow, 6u, 15u, 70u);
}

void akn_lf_transport_ow_write_bit(bool bit)
{
    if (!s_open) {
        return;
    }
    (void)akn_hal_od_slot(s_ow, bit ? 6u : 60u, 0u, 70u);
}
