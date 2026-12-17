/*
 * ui_port_ir.c — host UI test port: settable akn_ir backend
 * (ui_port_ir.h). By default transmissions complete at once (TX_DONE
 * published); ui_port_ir_hold_tx(true) keeps one in flight so the stop path
 * can be exercised.
 */
#include <string.h>
#include "akn_event.h"
#include "ui_port_ir.h"

#define SLOTS 8

static ir_signal_t s_queue[SLOTS];
static int s_head, s_count;
static ir_signal_t s_last_tx;
static int s_tx;
static int s_stops;
static bool s_rx_on;
static bool s_rx_avail = true;
static bool s_tx_avail = true;
static bool s_hold;
static bool s_pending;
static akn_err_t s_fail;

static void publish(int32_t what)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_IR;
    e.system.arg = what;
    (void)akn_event_publish(&e);
}

void ui_port_ir_reset(void)
{
    s_head = 0;
    s_count = 0;
    memset(&s_last_tx, 0, sizeof s_last_tx);
    s_tx = 0;
    s_stops = 0;
    s_rx_on = false;
    s_rx_avail = true;
    s_tx_avail = true;
    s_hold = false;
    s_pending = false;
    s_fail = AKN_OK;
}

void ui_port_ir_receive(const ir_signal_t *s)
{
    if (s_count < SLOTS) {
        s_queue[(s_head + s_count++) % SLOTS] = *s;
    }
    publish(AKN_IR_EVT_RX);
}

const ir_signal_t *ui_port_ir_last_tx(void)
{
    return &s_last_tx;
}

int ui_port_ir_tx_count(void)
{
    return s_tx;
}

int ui_port_ir_stop_count(void)
{
    return s_stops;
}

bool ui_port_ir_rx_on(void)
{
    return s_rx_on;
}

bool ui_port_ir_tx_pending(void)
{
    return s_pending;
}

void ui_port_ir_fail_next_tx(akn_err_t err)
{
    s_fail = err;
}

void ui_port_ir_set_available(bool rx, bool tx)
{
    s_rx_avail = rx;
    s_tx_avail = tx;
    if (!rx) {
        s_rx_on = false;
    }
}

void ui_port_ir_hold_tx(bool on)
{
    s_hold = on;
}

void ui_port_ir_complete_tx(bool ok)
{
    if (!s_pending) {
        return;
    }
    s_pending = false;
    publish(ok ? AKN_IR_EVT_TX_DONE : AKN_IR_EVT_TX_FAILED);
}

akn_err_t akn_ir_init(void)
{
    return AKN_OK;
}

bool akn_ir_fitted(void)
{
    return s_rx_avail && s_tx_avail;
}

bool akn_ir_rx_available(void)
{
    return s_rx_avail;
}

bool akn_ir_tx_available(void)
{
    return s_tx_avail;
}

akn_err_t akn_ir_rx_start(void)
{
    if (!s_rx_avail) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    s_rx_on = true;
    return AKN_OK;
}

akn_err_t akn_ir_rx_stop(void)
{
    if (!s_rx_avail) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    s_rx_on = false;
    return AKN_OK;
}

akn_err_t akn_ir_take(ir_signal_t *out)
{
    if (!s_rx_avail) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (s_count == 0) {
        return AKN_ERR_NOT_FOUND;
    }
    *out = s_queue[s_head];
    s_head = (s_head + 1) % SLOTS;
    s_count--;
    return AKN_OK;
}

akn_err_t akn_ir_transmit(const ir_signal_t *s, uint8_t repeats)
{
    (void)repeats;
    if (!s_tx_avail) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    if (s_fail != AKN_OK) {
        akn_err_t err = s_fail;
        s_fail = AKN_OK;
        return err;
    }
    s_last_tx = *s;
    s_tx++;
    if (s_hold) {
        s_pending = true;
    } else {
        publish(AKN_IR_EVT_TX_DONE);
    }
    return AKN_OK;
}

akn_err_t akn_ir_transmit_stop(void)
{
    if (!s_tx_avail) {
        return AKN_ERR_NOT_SUPPORTED;
    }
    s_stops++;
    if (s_pending) {
        s_pending = false;
        publish(AKN_IR_EVT_TX_STOPPED);
    }
    return AKN_OK;
}

akn_err_t akn_ir_stats(akn_ir_stats_t *out)
{
    *out = (akn_ir_stats_t){0};
    return AKN_OK;
}

/* Target-only tick source stubs (ir_tick.h): host tests publish
 * AKN_EVT_TICK themselves when they want the learn timeout to fire. */
akn_err_t irapp_tick_start(void);
void irapp_tick_stop(void);

akn_err_t irapp_tick_start(void)
{
    return AKN_OK;
}

void irapp_tick_stop(void)
{
}
