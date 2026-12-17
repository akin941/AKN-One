/*
 * ui_port_ir.c — host UI test port: settable akn_ir backend
 * (ui_port_ir.h). Transmissions complete at once (TX_DONE published).
 */
#include "akn_event.h"
#include "ui_port_ir.h"

#define SLOTS 8

static ir_signal_t s_queue[SLOTS];
static int s_head, s_count;
static ir_signal_t s_last_tx;
static int s_tx;
static bool s_rx_on;
static akn_err_t s_fail;

static void publish(int32_t what)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_IR;
    e.system.arg = what;
    (void)akn_event_publish(&e);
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

bool ui_port_ir_rx_on(void)
{
    return s_rx_on;
}

void ui_port_ir_fail_next_tx(akn_err_t err)
{
    s_fail = err;
}

akn_err_t akn_ir_init(void)
{
    return AKN_OK;
}

akn_err_t akn_ir_rx_start(void)
{
    s_rx_on = true;
    return AKN_OK;
}

akn_err_t akn_ir_rx_stop(void)
{
    s_rx_on = false;
    return AKN_OK;
}

akn_err_t akn_ir_take(ir_signal_t *out)
{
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
    if (s_fail != AKN_OK) {
        akn_err_t err = s_fail;
        s_fail = AKN_OK;
        return err;
    }
    s_last_tx = *s;
    s_tx++;
    publish(AKN_IR_EVT_TX_DONE);
    return AKN_OK;
}

akn_err_t akn_ir_stats(akn_ir_stats_t *out)
{
    *out = (akn_ir_stats_t){0};
    return AKN_OK;
}
