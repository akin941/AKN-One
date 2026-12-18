/*
 * node_ir.c — optional IR capture/transmit port on the ESP32-C3 helper node
 * (AKN-0036, ADR-0084). The only ESP-IDF RMT caller in the node firmware.
 * The pure IR codecs, symbol conversion and tx gate from components/akn_ir
 * are compiled into the node unchanged.
 *
 * Lazy channel creation on the first command (nothing at boot); capture is
 * bounded by the requested duration (2..10 s) and disables the RX channel
 * afterwards; a transmit is bounded by the pure gate (1..3 total frames,
 * <= 1 s of signal together). Logs carry the protocol name/raw count only,
 * never the address or command (the screen shows them).
 */
#include "node_ir.h"

#include <stdio.h>
#include <string.h>

#include "driver/rmt_encoder.h"
#include "driver/rmt_rx.h"
#include "driver/rmt_tx.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/task.h"
#include "ir_codec.h"
#include "ir_symbols.h"
#include "ir_tx_guard.h"
#include "node_pins.h"

#define NODE_IR_RESOLUTION_HZ 1000000u
#define NODE_IR_RX_SYMBOLS    (IR_MAX_DURATIONS / 2u + 2u)
#define NODE_IR_TX_SYMBOLS    (IR_MAX_DURATIONS / 2u + 34u)
#define NODE_IR_MEM_BLOCK     64u
#define NODE_IR_GLITCH_NS     1250u
#define NODE_IR_IDLE_NS       12000000u

static const char *TAG = "node_ir";

static bool s_rtx_ready;
static rmt_channel_handle_t s_rx;
static QueueHandle_t s_rx_q;
static rmt_symbol_word_t s_rx_buf[NODE_IR_RX_SYMBOLS];
static const rmt_receive_config_t k_rx_cfg = {
    .signal_range_min_ns = NODE_IR_GLITCH_NS,
    .signal_range_max_ns = NODE_IR_IDLE_NS,
};

static bool s_ttx_ready;
static rmt_channel_handle_t s_tx;
static rmt_encoder_handle_t s_copy;
static rmt_symbol_word_t s_tx_buf[NODE_IR_TX_SYMBOLS];

static bool on_recv_done(rmt_channel_handle_t chan, const rmt_rx_done_event_data_t *edata,
                         void *ctx)
{
    (void)chan;
    (void)ctx;
    uint32_t symbols = (uint32_t)edata->num_symbols;
    BaseType_t woken = pdFALSE;
    if (s_rx_q != NULL) {
        (void)xQueueSendFromISR(s_rx_q, &symbols, &woken);
    }
    return woken == pdTRUE;
}

static akn_err_t ensure_rx(void)
{
    if (s_rtx_ready) {
        return AKN_OK;
    }
    if (s_rx_q == NULL) {
        s_rx_q = xQueueCreate(4u, sizeof(uint32_t));
        if (s_rx_q == NULL) {
            return AKN_ERR_NO_MEM;
        }
    }
    const rmt_rx_channel_config_t cfg = {
        .gpio_num = NODE_PIN_IR_RX,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = NODE_IR_RESOLUTION_HZ,
        .mem_block_symbols = NODE_IR_MEM_BLOCK,
    };
    const rmt_rx_event_callbacks_t cbs = {.on_recv_done = on_recv_done};
    if (rmt_new_rx_channel(&cfg, &s_rx) != ESP_OK ||
        rmt_rx_register_event_callbacks(s_rx, &cbs, NULL) != ESP_OK) {
        s_rx = NULL;
        return AKN_ERR_IO;
    }
    s_rtx_ready = true;
    return AKN_OK;
}

static akn_err_t ensure_tx(void)
{
    if (s_ttx_ready) {
        return AKN_OK;
    }
    const rmt_tx_channel_config_t cfg = {
        .gpio_num = NODE_PIN_IR_TX,
        .clk_src = RMT_CLK_SRC_DEFAULT,
        .resolution_hz = NODE_IR_RESOLUTION_HZ,
        .mem_block_symbols = NODE_IR_MEM_BLOCK,
        .trans_queue_depth = 1,
    };
    const rmt_copy_encoder_config_t copy_cfg = {};
    if (rmt_new_tx_channel(&cfg, &s_tx) != ESP_OK ||
        rmt_new_copy_encoder(&copy_cfg, &s_copy) != ESP_OK || rmt_enable(s_tx) != ESP_OK) {
        s_tx = NULL;
        s_copy = NULL;
        return AKN_ERR_IO;
    }
    s_ttx_ready = true;
    return AKN_OK;
}

static void protocol_bits(uint8_t protocol, uint8_t *addr_bits, uint8_t *cmd_bits)
{
    switch (protocol) {
        case NODE_PROTO_IR_PROTO_NEC:
            *addr_bits = 8u;
            *cmd_bits = 8u;
            break;
        case NODE_PROTO_IR_PROTO_NECX:
            *addr_bits = 16u;
            *cmd_bits = 8u;
            break;
        case NODE_PROTO_IR_PROTO_RC5:
            *addr_bits = 5u;
            *cmd_bits = 7u;
            break;
        case NODE_PROTO_IR_PROTO_RC6:
            *addr_bits = 8u;
            *cmd_bits = 8u;
            break;
        case NODE_PROTO_IR_PROTO_SIRC12:
            *addr_bits = 5u;
            *cmd_bits = 7u;
            break;
        case NODE_PROTO_IR_PROTO_SIRC15:
            *addr_bits = 8u;
            *cmd_bits = 7u;
            break;
        case NODE_PROTO_IR_PROTO_SIRC20:
            *addr_bits = 13u;
            *cmd_bits = 7u;
            break;
        default:
            *addr_bits = 0u;
            *cmd_bits = 0u;
            break;
    }
}

static void set_line(node_ir_capture_result_t *out, const char *line, size_t len)
{
    if (len > NODE_PROTO_IR_LINE_MAX) {
        len = NODE_PROTO_IR_LINE_MAX;
    }
    out->line_len = (uint8_t)len;
    if (len > 0u) {
        memcpy(out->line, line, len);
    }
}

void node_ir_init(void)
{
    /* Boot-time reset of cached state only: no RMT/pin call (lazy open). */
    s_rtx_ready = false;
    s_rx = NULL;
    s_ttx_ready = false;
    s_tx = NULL;
    s_copy = NULL;
}

akn_err_t node_ir_capture(uint8_t duration_s, node_ir_capture_result_t *out)
{
    if (out == NULL || duration_s < NODE_PROTO_IR_MIN_DURATION_S ||
        duration_s > NODE_PROTO_IR_MAX_DURATION_S) {
        return AKN_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof(*out));
    akn_err_t err = ensure_rx();
    if (err != AKN_OK) {
        return AKN_ERR_IO;
    }
    (void)xQueueReset(s_rx_q);
    if (rmt_enable(s_rx) != ESP_OK) {
        return AKN_ERR_IO;
    }
    if (rmt_receive(s_rx, s_rx_buf, sizeof s_rx_buf, &k_rx_cfg) != ESP_OK) {
        (void)rmt_disable(s_rx);
        return AKN_ERR_IO;
    }
    uint32_t symbols = 0u;
    bool got = xQueueReceive(s_rx_q, &symbols, pdMS_TO_TICKS((uint32_t)duration_s * 1000u)) ==
               pdTRUE;
    (void)rmt_disable(s_rx);
    ir_timings_t timings;
    memset(&timings, 0, sizeof timings);
    bool fits = got && symbols > 0u &&
                ir_symbols_to_timings((const uint32_t *)s_rx_buf, (size_t)symbols, &timings) &&
                timings.n > 0u;
    if (!fits) {
        const char *line = got ? "overflow" : "no signal";
        set_line(out, line, strlen(line));
        out->protocol = NODE_PROTO_IR_PROTO_RAW;
        ESP_LOGI(TAG, "capture raw n=0 (%s)", line);
        return AKN_OK;
    }
    ir_frame_t frame;
    ir_protocol_t protocol = ir_decode(&timings, &frame);
    out->raw_count = timings.n;
    char line[NODE_PROTO_IR_LINE_MAX + 1u];
    if (protocol == IR_PROTO_UNKNOWN) {
        out->protocol = NODE_PROTO_IR_PROTO_RAW;
        (void)snprintf(line, sizeof line, "RAW n=%u", (unsigned)timings.n);
    } else {
        out->protocol = (uint8_t)protocol;
        out->flags = (uint8_t)((frame.repeat ? NODE_PROTO_IR_FLAG_REPEAT : 0u) |
                               (frame.toggle != 0u ? NODE_PROTO_IR_FLAG_TOGGLE : 0u));
        protocol_bits(out->protocol, &out->addr_bits, &out->cmd_bits);
        out->address = frame.address;
        out->command = frame.command;
        (void)snprintf(line, sizeof line, "%s addr=0x%04X cmd=0x%02X",
                       ir_protocol_name(protocol), (unsigned)frame.address,
                       (unsigned)frame.command);
    }
    set_line(out, line, strlen(line));
    ESP_LOGI(TAG, "capture done proto=%s raw=%u", ir_protocol_name(protocol),
             (unsigned)out->raw_count);
    return AKN_OK;
}

static akn_err_t wait_tx_done(uint32_t limit_ms)
{
    esp_err_t e = rmt_tx_wait_all_done(s_tx, (int)limit_ms);
    return e == ESP_OK ? AKN_OK : AKN_ERR_IO;
}

static void wait_period_ms(uint32_t started_ms, uint32_t period_ms)
{
    for (;;) {
        uint32_t now = (uint32_t)((uint64_t)esp_timer_get_time() / 1000u);
        uint32_t elapsed = now - started_ms;
        if (elapsed >= period_ms) {
            return;
        }
        uint32_t left = period_ms - elapsed;
        vTaskDelay(pdMS_TO_TICKS(left > 10u ? 10u : left));
    }
}

akn_err_t node_ir_send(const node_ir_send_req_t *req)
{
    if (req == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = ensure_tx();
    if (err != AKN_OK) {
        return AKN_ERR_IO;
    }
    ir_frame_t frame;
    memset(&frame, 0, sizeof frame);
    frame.protocol = (ir_protocol_t)req->protocol;
    frame.repeat = false;
    frame.toggle = (req->flags & NODE_PROTO_IR_SEND_FLAG_TOGGLE) != 0u ? 1u : 0u;
    frame.address = req->address;
    frame.command = req->command;
    ir_timings_t timings;
    memset(&timings, 0, sizeof timings);
    uint32_t carrier_hz = 0u;
    if (ir_encode(&frame, &timings, &carrier_hz) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    ir_signal_t sig;
    memset(&sig, 0, sizeof sig);
    sig.timings = timings;
    sig.carrier_hz = carrier_hz;
    sig.frame = frame;
    uint8_t extras = (uint8_t)(req->repeats - 1u);
    ir_tx_plan_t plan;
    if (ir_tx_check(&sig, extras, &plan) != AKN_OK) {
        return AKN_ERR_INVALID_ARG;
    }
    size_t words = 0u;
    if (!ir_timings_to_symbols(&timings, (uint32_t *)s_tx_buf, NODE_IR_TX_SYMBOLS, &words) ||
        words == 0u) {
        return AKN_ERR_INVALID_ARG;
    }
    const rmt_carrier_config_t carrier = {
        .frequency_hz = carrier_hz,
        .duty_cycle = (float)IR_TX_DUTY_PCT / 100.0f,
    };
    if (rmt_disable(s_tx) != ESP_OK || rmt_apply_carrier(s_tx, &carrier) != ESP_OK ||
        rmt_enable(s_tx) != ESP_OK) {
        return AKN_ERR_IO;
    }
    const rmt_transmit_config_t cfg = {.loop_count = 0};
    for (uint8_t k = 0u; k <= extras; k++) {
        uint32_t started_ms = (uint32_t)((uint64_t)esp_timer_get_time() / 1000u);
        if (rmt_transmit(s_tx, s_copy, s_tx_buf, words * sizeof(s_tx_buf[0]), &cfg) != ESP_OK) {
            (void)rmt_disable(s_tx);
            (void)rmt_enable(s_tx);
            return AKN_ERR_IO;
        }
        err = wait_tx_done(plan.signal_us / 1000u + 100u);
        if (err != AKN_OK) {
            (void)rmt_disable(s_tx);
            (void)rmt_enable(s_tx);
            return err;
        }
        if (k < extras) {
            wait_period_ms(started_ms, plan.period_ms);
        }
    }
    ESP_LOGI(TAG, "send done proto=%s repeats=%u", ir_protocol_name(frame.protocol),
             (unsigned)req->repeats);
    return AKN_OK;
}
