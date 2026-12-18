/*
 * node_ir.h — optional IR capture/transmit on the ESP32-C3 helper node
 * (AKN-0036, ADR-0084; HARDWARE.md §4.1). The pure IR codecs
 * (`components/akn_ir/ir_codec.c`, protocol codecs, `ir_symbols.c`,
 * `ir_tx_guard.c`) are compiled into the node unchanged; this port owns the
 * ESP-IDF RMT calls and the pin numbers (node_pins.h).
 *
 * No initialisation at boot: the RMT RX/TX channels are created lazily on the
 * first command. Capture listens for up to duration_s (2..10 s) for one frame
 * and decodes NEC/NECX/RC5/RC6/SIRC12/15/20 with the existing pure decoders;
 * an unrecognised frame is reported as RAW with the bounded raw pulse count.
 * Transmit encodes protocol + address/command (toggle flag) and sends 1..3
 * frames through the pure tx gate (<= 1 s of signal, 30..60 kHz carrier).
 */
#pragma once

#include <stdint.h>

#include "akn_err.h"
#include "node_proto.h"

/* Reset the cached state only (no RMT/pin call). Call once at boot. */
void node_ir_init(void);

/*
 * Bounded capture: returns AKN_OK with the decoded result (protocol 0 RAW and
 * raw_count 0 when nothing was received), AKN_ERR_INVALID_ARG for a bad
 * duration, AKN_ERR_IO when the RMT channel cannot be created/armed.
 */
akn_err_t node_ir_capture(uint8_t duration_s, node_ir_capture_result_t *out);

/*
 * Bounded transmit of 1..3 frames (the wire `repeats` is the total frame
 * count; the pure gate gets repeats - 1 extra frames). Returns AKN_OK on a
 * completed transmission, AKN_ERR_INVALID_ARG for a rejected frame/timing and
 * AKN_ERR_IO on an RMT failure.
 */
akn_err_t node_ir_send(const node_ir_send_req_t *req);
