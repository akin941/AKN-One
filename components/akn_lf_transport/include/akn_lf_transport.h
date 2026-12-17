/*
 * akn_lf_transport.h — the LF lab module's wires (TASKS.md AKN-1104, ADR-0034 §4, ADR-0035).
 * The only code that touches the module's pins: the 125 kHz carrier on MOD_IRQ0, the envelope
 * comparator's edges on MOD_IRQ1, and the 1-Wire line on MOD_CS. No pin number is known here:
 * the lease names them. The emulator LF test image substitutes this component with a fake.
 *
 * Read-only by construction: there is no function that modulates the carrier, emulates a tag or
 * writes one. The carrier is a steady 125 kHz field, on only between reader_start and
 * reader_stop. The 1-Wire bit slots are the bus timing only; which bytes go on the wire is
 * decided by the pure akn_onewire core's command table (ADR-0034 §4), and only akn_lf's bus
 * adapter calls them (scripts/check_lf_ro.py, AKN-1107).
 *
 * One caller at a time: akn_lf.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"
#include "akn_module.h"

/* An envelope edge interval in microseconds: > 0 high, < 0 low (lf_sym_t's representation). */
typedef int32_t akn_lf_edge_t;

#define AKN_LF_CARRIER_HZ 125000u

/*
 * Takes the lease's three lines and releases the 1-Wire line high (open drain, the module's
 * pull-up). Allocates nothing else: no LEDC timer, no RMT channel. AKN_ERR_BUSY while open,
 * AKN_ERR_STATE for a stale lease, AKN_ERR_NOT_SUPPORTED when a line is not claimed.
 */
akn_err_t akn_lf_transport_open(const akn_module_lease_t *lease);
void akn_lf_transport_close(void);

/* The 1-Wire line reads high at idle (the pull-up is fitted, nothing holds it low). */
bool akn_lf_transport_line_idle_high(void);

/*
 * The reader: the carrier on and an RMT receive channel on the envelope. reader_take waits up to
 * timeout_ms and returns how many edge intervals it wrote (0: none), at most 128 per call.
 * reader_stop turns the carrier off, the pin low, and frees both; safe when not started.
 */
akn_err_t akn_lf_transport_reader_start(void);
size_t akn_lf_transport_reader_take(akn_lf_edge_t *out, size_t max, uint32_t timeout_ms);
void akn_lf_transport_reader_stop(void);

/* The 1-Wire slots (standard speed). reset: true on a presence pulse. */
bool akn_lf_transport_ow_reset(void);
bool akn_lf_transport_ow_read_bit(void);
void akn_lf_transport_ow_write_bit(bool bit);
