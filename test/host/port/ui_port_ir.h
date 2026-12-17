/*
 * ui_port_ir.h — host UI test port: a akn_ir backend the test drives
 * (TASKS.md AKN-0304/0305): captures it queues, transmissions it records.
 */
#pragma once

#include <stdbool.h>
#include "akn_ir.h"

/* Queues a capture for akn_ir_take() and publishes AKN_SYS_IR / RX. */
void ui_port_ir_receive(const ir_signal_t *s);
/* What akn_ir_transmit() was last given; counts. */
const ir_signal_t *ui_port_ir_last_tx(void);
int ui_port_ir_tx_count(void);
bool ui_port_ir_rx_on(void);
/* The next akn_ir_transmit() returns err (AKN_OK: normal). */
void ui_port_ir_fail_next_tx(akn_err_t err);
