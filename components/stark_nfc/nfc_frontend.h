/*
 * nfc_frontend.h — private to stark_nfc: the seam between the reader chip and everything
 * above it (STARK-1603, ADR-0045). The reader, writer and dump (nfc_reader.c,
 * nfc_writer.c) and the NFC task (stark_nfc.c) talk to a frontend; a frontend is one
 * chip's driver behind these calls:
 *   - nfc_frontend_pn532(): the PN532 over I2C (pn532.c), exactly the commands the reader
 *     issued before the seam existed (InListPassiveTarget, InDataExchange, InRelease);
 *   - nfc_frontend_rc522(): the MFRC522 over SPI (rc522.c).
 * Pure. Both offer one 106 kbit/s type A target, frames to it, and nothing else:
 * no authentication, raw-command passthrough, UID change or emulation exists behind it
 * (SECURITY_SCOPE §2/§3, ADR-0020 §5).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nfc_types.h"
#include "pn532.h"
#include "rc522.h"
#include "stark_err.h"

#define NFC_EXCHANGE_CMD_MAX   6u  /* the longest tag command: WRITE, 0xA2 page + 4 bytes */
#define NFC_EXCHANGE_REPLY_MAX 32u /* the longest reply asked for */

/* What detection found: for the PN532 its IC, firmware version and revision; for the
 * RC522 its VersionReg in ver (ic and rev 0). */
typedef struct {
    uint8_t ic, ver, rev;
} nfc_chip_t;

typedef struct {
    const char *name; /* "pn532", "rc522" */
    /* Detects and initialises the chip, field off. STARK_ERR_NOT_FOUND: nothing answers;
     * STARK_ERR_NOT_SUPPORTED: another chip (*chip says which). */
    stark_err_t (*detect)(void *ctx, nfc_chip_t *chip);
    stark_err_t (*field)(void *ctx, bool on);
    /* One 106 kbit/s type A target, selected: *found and its UID, ATQA and SAK (tech and
     * pages are left for nfc_reader_read()). No tag is *found false and STARK_OK. */
    stark_err_t (*poll)(void *ctx, bool *found, nfc_tag_t *tag);
    /* A frame to the selected tag, CRC handled by the chip or the driver: STARK_ERR_NOT_FOUND
     * when it did not answer (it left), STARK_ERR_IO when it refused or the reply was
     * corrupt. n <= NFC_EXCHANGE_CMD_MAX, cap <= NFC_EXCHANGE_REPLY_MAX. */
    stark_err_t (*exchange)(void *ctx, const uint8_t *cmd, size_t n, uint8_t *out, size_t cap,
                            size_t *got);
    /* Lets the selected tag go (InRelease / HLTA). */
    void (*release)(void *ctx);
    void *ctx;
} nfc_frontend_t;

void nfc_frontend_pn532(nfc_frontend_t *fe, pn532_t *d);
void nfc_frontend_rc522(nfc_frontend_t *fe, rc522_t *d);
