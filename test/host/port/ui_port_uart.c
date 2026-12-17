/*
 * ui_port_uart.c — the host UI port's lab service, UART group (ui_port_uart.h): akn_lab.h's
 * akn_lab_uart_*() over lab_uart_svc.c, the pin hold of lab_pins.c, the host shim of the
 * transport and the fake peer. It mirrors akn_lab.c (components/akn_lab), which adds the locks
 * and the real clock; the decisions, the log lines and the events are the same.
 */
#include "ui_port_uart.h"
#include <stdio.h>
#include <string.h>
#include "fake_lab.h"
#include "lab_pins.h"
#include "lab_transport_uart_host.h"
#include "lab_uart_svc.h"
#include "akn_event.h"
#include "akn_log.h"

/* HARDWARE.md §2's map as far as the UART reads it: the two lab pins. */
static const akn_board_pins_t k_map = {
    .lab_uart_tx = 38,
    .lab_uart_rx = 39,
    .lab_uart_level_mv = AKN_BOARD_LAB_UART_LEVEL_3V3,
    .module = {{.cs = 40, .irq0 = 41, .irq1 = 42, .en = -1, .eeprom_addr = 0x50},
               {.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1, .eeprom_addr = 0x51}},
};
static akn_board_pins_t s_map;

const akn_board_pins_t *akn_board_pins(void)
{
    return &s_map;
}

static lab_pins_t s_pins;
static lab_uart_ses_t s_ses;
static volatile bool s_cancel;
static unsigned s_data_events;
static unsigned s_error_events;

static size_t pio_list(void *ctx, akn_module_entry_t *out, size_t max)
{
    (void)ctx;
    (void)out;
    (void)max;
    return 0;
}

static akn_err_t pio_pad_in(void *ctx, int pin, uint8_t pull)
{
    (void)ctx;
    return fake_lab_pad_in(pin, pull);
}

static akn_err_t pio_pad_out(void *ctx, int pin, bool level)
{
    (void)ctx;
    return fake_lab_pad_out(pin, level);
}

static akn_err_t pio_pad_read(void *ctx, int pin, bool *level)
{
    (void)ctx;
    return fake_lab_pad_read(pin, level);
}

static akn_err_t pio_pad_hiz(void *ctx, int pin)
{
    (void)ctx;
    return fake_lab_pad_hiz(pin);
}

static void pio_delay(void *ctx, uint32_t us)
{
    (void)ctx;
    (void)us;
}

static void pio_log(void *ctx, lab_log_t what, int a, int b)
{
    (void)ctx;
    (void)what;
    (void)a;
    (void)b;
}

static akn_err_t uio_pin_acquire(void *ctx, int pin)
{
    (void)ctx;
    return lab_pins_acquire(&s_pins, pin, "uart");
}

static void uio_pin_release(void *ctx, int pin)
{
    (void)ctx;
    lab_pins_release(&s_pins, pin);
    AKN_LOGI("lab", "released pin %d", pin);
}

static akn_err_t uio_pin_arm(void *ctx, int pin)
{
    (void)ctx;
    return lab_pins_arm(&s_pins, pin);
}

static akn_err_t uio_pad_in(void *ctx, int pin)
{
    (void)ctx;
    return lab_pins_input(&s_pins, pin, AKN_LAB_PULL_NONE);
}

static akn_err_t uio_pad_edges(void *ctx, int pin, uint32_t window_us, uint32_t *ts, size_t cap,
                                 size_t *n, uint32_t *seen, bool *first_level)
{
    (void)ctx;
    return fake_lab_pad_edges(pin, window_us, ts, cap, n, seen, first_level);
}

static uint32_t uio_tick_hz(void *ctx)
{
    (void)ctx;
    return FAKE_LAB_TICK_HZ;
}

static akn_err_t uio_open(void *ctx, uint32_t baud, uint8_t fmt, size_t rx_buf, bool tx)
{
    (void)ctx;
    return akn_lab_transport_uart_open(baud, fmt, rx_buf, tx);
}

static akn_err_t uio_set_baud(void *ctx, uint32_t baud)
{
    (void)ctx;
    return akn_lab_transport_uart_set_baud(baud);
}

static int uio_read(void *ctx, uint8_t *buf, size_t max, uint32_t timeout_ms,
                    akn_lab_uart_err_t *errs)
{
    (void)ctx;
    return akn_lab_transport_uart_read(buf, max, timeout_ms, errs);
}

static int uio_write(void *ctx, const uint8_t *buf, size_t n, uint32_t timeout_ms)
{
    (void)ctx;
    return akn_lab_transport_uart_write(buf, n, timeout_ms);
}

static void uio_close(void *ctx)
{
    (void)ctx;
    akn_lab_transport_uart_close();
}

static uint32_t uio_now_ms(void *ctx)
{
    (void)ctx;
    return (uint32_t)(lab_uart_host_time_us() / 1000u);
}

static bool uio_cancelled(void *ctx)
{
    (void)ctx;
    return s_cancel;
}

static void uio_log(void *ctx, lab_uart_log_t what, const void *p, uint32_t a, uint32_t b)
{
    (void)ctx;
    char text[48];
    switch (what) {
        case LAB_UART_LOG_OPEN:
            AKN_LOGI("lab", "uart open %u %s", (unsigned)a, akn_lab_uart_fmt_name(b));
            break;
        case LAB_UART_LOG_TX_ON:
            AKN_LOGI("lab", "uart tx on");
            break;
        case LAB_UART_LOG_CLOSED:
            AKN_LOGI("lab", "uart closed");
            break;
        case LAB_UART_LOG_SEND:
            AKN_LOGI("lab", "uart send %u bytes", (unsigned)a);
            break;
        case LAB_UART_LOG_LOOP:
            akn_lab_loop_log_text(p, text, sizeof text);
            AKN_LOGI("lab", "uart loop %s", text);
            break;
        case LAB_UART_LOG_AUTOBAUD:
            AKN_LOGI("lab", "autobaud %s", akn_lab_autobaud_text(p, text, sizeof text));
            break;
        case LAB_UART_LOG_FAILED:
        default:
            AKN_LOGW("lab", "uart failed: %s", akn_err_str((akn_err_t)a));
            break;
    }
}

static void uio_note(void *ctx, lab_uart_note_t what)
{
    (void)ctx;
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_LAB;
    if (what == LAB_UART_NOTE_ERROR) {
        e.system.arg = AKN_LAB_EVT_UART_ERROR;
        s_error_events++;
    } else {
        e.system.arg = AKN_LAB_EVT_UART_DATA;
        s_data_events++;
    }
    (void)akn_event_publish(&e);
}

void ui_port_uart_reset(void)
{
    ui_port_uart_reset_with(&k_map);
}

void ui_port_uart_reset_with(const akn_board_pins_t *map)
{
    s_map = map != NULL ? *map : k_map;
    fake_lab_reset();
    lab_uart_host_reset();
    s_cancel = false;
    s_data_events = 0;
    s_error_events = 0;
    const lab_io_t pio = {.list = pio_list,
                          .pad_in = pio_pad_in,
                          .pad_out = pio_pad_out,
                          .pad_read = pio_pad_read,
                          .pad_hiz = pio_pad_hiz,
                          .delay_us = pio_delay,
                          .log = pio_log};
    lab_pins_init(&s_pins, &pio, &s_map);
    const lab_uart_io_t uio = {.pin_acquire = uio_pin_acquire,
                               .pin_release = uio_pin_release,
                               .pin_arm = uio_pin_arm,
                               .pad_in = uio_pad_in,
                               .pad_edges = uio_pad_edges,
                               .tick_hz = uio_tick_hz,
                               .open = uio_open,
                               .set_baud = uio_set_baud,
                               .read = uio_read,
                               .write = uio_write,
                               .close = uio_close,
                               .now_ms = uio_now_ms,
                               .cancelled = uio_cancelled,
                               .log = uio_log,
                               .note = uio_note};
    lab_uartsvc_init(&s_ses, &uio, &s_map);
    fake_lab_uart_pins(s_map.lab_uart_tx, s_map.lab_uart_rx);
}

bool ui_port_uart_held(int pin)
{
    akn_lab_pin_t list[8];
    size_t n = lab_pins_list(&s_pins, list, 8);
    for (size_t i = 0; i < n; i++) {
        if (list[i].pin == pin) {
            return list[i].held;
        }
    }
    return false;
}

akn_err_t ui_port_uart_take(int pin)
{
    return lab_pins_acquire(&s_pins, pin, "gpio");
}

void ui_port_uart_give(int pin)
{
    lab_pins_release(&s_pins, pin);
}

unsigned ui_port_uart_opens(void)
{
    return lab_uart_host_opens();
}

unsigned ui_port_uart_closes(void)
{
    return lab_uart_host_closes();
}

void ui_port_uart_fail(int call, int after)
{
    lab_uart_host_fail((lab_uart_host_call_t)call, after);
}

unsigned ui_port_uart_data_events(void)
{
    return s_data_events;
}

unsigned ui_port_uart_error_events(void)
{
    return s_error_events;
}

uint64_t ui_port_uart_time_us(void)
{
    return lab_uart_host_time_us();
}

void ui_port_uart_advance_us(uint64_t us)
{
    lab_uart_host_set_time_us(lab_uart_host_time_us() + us);
}

/* ---- akn_lab.h ---------------------------------------------------------------------------- */

akn_err_t akn_lab_uart_open(size_t baud_index, size_t fmt_index)
{
    s_cancel = false;
    return lab_uartsvc_open(&s_ses, baud_index, fmt_index);
}

akn_err_t akn_lab_uart_tx_enable(void)
{
    return lab_uartsvc_tx_enable(&s_ses);
}

akn_err_t akn_lab_uart_set_format(size_t baud_index, size_t fmt_index)
{
    return lab_uartsvc_set_format(&s_ses, baud_index, fmt_index);
}

akn_err_t akn_lab_uart_poll(uint8_t *chunk, size_t max, uint32_t timeout_ms, size_t *got)
{
    return lab_uartsvc_poll(&s_ses, chunk, max, timeout_ms, got);
}

size_t akn_lab_uart_ring_read(size_t skip, uint8_t *out, size_t max)
{
    return lab_uartsvc_ring_read(&s_ses, skip, out, max);
}

void akn_lab_uart_stats(akn_lab_uart_stats_t *out)
{
    lab_uartsvc_stats(&s_ses, out);
}

void akn_lab_uart_clear(void)
{
    lab_uartsvc_clear(&s_ses);
}

akn_err_t akn_lab_uart_send(const uint8_t *buf, size_t n)
{
    return lab_uartsvc_send(&s_ses, buf, n);
}

akn_err_t akn_lab_uart_loop_test(akn_lab_loop_t *out)
{
    s_cancel = false;
    return lab_uartsvc_loop_test(&s_ses, out);
}

akn_err_t akn_lab_uart_autobaud(akn_lab_autobaud_t *out)
{
    s_cancel = false;
    return lab_uartsvc_autobaud(&s_ses, out);
}

void akn_lab_uart_cancel(void)
{
    s_cancel = true;
}

void akn_lab_uart_close(void)
{
    lab_uartsvc_close(&s_ses);
}
