/*
 * ui_port_ir.h — host UI test port: a akn_ir backend the test drives
 * (TASKS.md AKN-0304/0305/0015): captures it queues, transmissions it
 * records, optional hardware availability and a hold/stop hook for the
 * transmit stop path.
 */
#pragma once

#include <stdbool.h>
#include "akn_ir.h"

/* Clears captures, counts, failures, availability and pending TX. */
void ui_port_ir_reset(void);
/* Queues a capture for akn_ir_take() and publishes AKN_SYS_IR / RX. */
void ui_port_ir_receive(const ir_signal_t *s);
/* What akn_ir_transmit() was last given; counts. */
const ir_signal_t *ui_port_ir_last_tx(void);
int ui_port_ir_tx_count(void);
bool ui_port_ir_rx_on(void);
/* The next akn_ir_transmit() returns err (AKN_OK: normal). */
void ui_port_ir_fail_next_tx(akn_err_t err);
/* Which directions report available (default both true). */
void ui_port_ir_set_available(bool rx, bool tx);
/* When on, a transmission stays in flight until completed or stopped. */
void ui_port_ir_hold_tx(bool on);
void ui_port_ir_complete_tx(bool ok);
int ui_port_ir_stop_count(void); /* akn_ir_transmit_stop() calls */
bool ui_port_ir_tx_pending(void);
