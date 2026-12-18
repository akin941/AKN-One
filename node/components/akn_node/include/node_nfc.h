/*
 * node_nfc.h — optional RC522 NFC reader on the ESP32-C3 helper node
 * (AKN-0036, ADR-0084; HARDWARE.md §4.1). Read-only identification: WUPA,
 * anticollision, SELECT over the cascade levels, UID/ATQA/SAK and the inferred
 * card type. The pure MFRC522 driver (`components/akn_nfc/rc522.c`) and the
 * pure identifier (`nfc_ident.c`) are compiled into the node unchanged; this
 * port owns the ESP-IDF SPI2 calls and the pin numbers (node_pins.h).
 *
 * No initialisation at boot: the SPI bus and the chip are brought up lazily on
 * the first node_nfc_read() and the RF field is switched off after every read.
 * A node_nfc_read() polls until a tag answers or timeout_s elapses (1..5 s).
 */
#pragma once

#include <stdint.h>

#include "akn_err.h"
#include "node_proto.h"

/* Reset the cached state only (no SPI/pin/chip call). Call once at boot. */
void node_nfc_init(void);

/*
 * Bounded read: returns AKN_OK with out->found = 1 (uid/atqa/sak/type filled)
 * or found = 0 when no tag answered before timeout_s, AKN_ERR_INVALID_ARG for a
 * bad timeout, AKN_ERR_IO when the SPI bus or the RC522 does not answer.
 */
akn_err_t node_nfc_read(uint8_t timeout_s, node_nfc_tag_t *out);
