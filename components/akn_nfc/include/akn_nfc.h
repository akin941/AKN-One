/*
 * akn_nfc.h — L3 NFC service (TASKS.md AKN-0402…0405, ADR-0020):
 * a PN532 on the shared I2C bus, or (AKN-1603, ADR-0045) an MFRC522 on the
 * shared SPI2 bus, reached through akn_nfc_transport. The pure core (ndef.h,
 * pn532.c, rc522.c and friends) makes every protocol decision.
 *
 * Module state changes and tag events are published as AKN_EVT_SYSTEM /
 * AKN_SYS_NFC with system.arg = one of AKN_NFC_EVT_*.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "mifare.h"
#include "nfc_dump.h"
#include "nfc_types.h"
#include "akn_err.h"

#define AKN_SYS_NFC              5u

#define AKN_NFC_EVT_TAG          1 /* a tag was read */
#define AKN_NFC_EVT_LEFT         2 /* the tag left the field */
#define AKN_NFC_EVT_MODULE       3 /* akn_nfc_module() changed */
#define AKN_NFC_EVT_WRITE_DONE   4
#define AKN_NFC_EVT_WRITE_FAILED 5
#define AKN_NFC_EVT_DUMP_DONE    6
#define AKN_NFC_EVT_DUMP_FAILED  7
#define AKN_NFC_EVT_MIFARE_DONE   8 /* AKN-0013, ADR-0054 */
#define AKN_NFC_EVT_MIFARE_FAILED 9

typedef enum {
    AKN_NFC_NOT_FITTED, /* the board has no I2C pins (and no RC522) */
    AKN_NFC_ABSENT,     /* nothing (or not a PN532) answers at 0x24 */
    AKN_NFC_READY,
    AKN_NFC_LOST /* answered, then stopped answering (AKN-0403, AKN-0504) */
} akn_nfc_module_t;

/*
 * Opens the transport and detects the module (GetFirmwareVersion,
 * SAMConfiguration, one passive retry, field off). Logs `nfc: pn532 fw
 * <ver>.<rev>`, `nfc: no module (<err>)`, `nfc: unexpected chip 0x<ic>` or
 * `nfc: not fitted`. Only when no PN532 answers and the board wires an RC522
 * (nfc_spi_cs) is that tried, logging `nfc: rc522 version=0x<v>` when found.
 * A missing module is not an error: returns AKN_OK and
 * akn_nfc_module() says what was found. With an I2C bus the NFC task runs
 * either way and follows the reader while no app polls (field off, AKN-0504);
 * each change publishes AKN_NFC_EVT_MODULE.
 */
akn_err_t akn_nfc_init(void);
akn_nfc_module_t akn_nfc_module(void);

/* What reading the present tag gave (AKN-0403). */
typedef struct {
    nfc_tag_t tag;
    akn_err_t read_err;   /* AKN_OK, or why the NDEF read stopped */
    bool ndef_present;      /* Type 2 with a valid CC and an NDEF TLV */
    bool writable;          /* CC write access 0 */
    uint16_t ndef_capacity; /* the largest NDEF message the CC allows */
    uint16_t ndef_len;
    uint8_t ndef[NFC_NDEF_MAX];
} akn_nfc_read_t;

/*
 * Polling, receive-first (ADR-0020 §5): start turns the RF field on and polls
 * every CONFIG_AKN_NFC_POLL_MS; stop turns it off and forgets the tag. Both
 * return at once (the NFC task carries them out). AKN_ERR_NOT_SUPPORTED
 * without a ready module.
 */
akn_err_t akn_nfc_start(void);
akn_err_t akn_nfc_stop(void);

/* A copy of the present tag's snapshot; AKN_ERR_NOT_FOUND when none. */
akn_err_t akn_nfc_take(akn_nfc_read_t *out);

/*
 * Writes msg as the NDEF message of the tag whose UID is given — only that
 * tag — then reads it back (AKN-0404). Returns at once; AKN_SYS_NFC
 * WRITE_DONE or WRITE_FAILED follows, then the tag is read again (TAG).
 * AKN_ERR_STATE while not polling, AKN_ERR_BUSY while a write is pending.
 * Callers confirm with the user first (SECURITY_SCOPE §2, ADR-0020 §5).
 */
akn_err_t akn_nfc_write_ndef(const uint8_t *uid, uint8_t uid_len, const uint8_t *msg,
                                 size_t len);
/* The last write's outcome (nfc_writer.h lists the errors). */
akn_err_t akn_nfc_write_result(void);

/*
 * Dumps the present tag into *out — the caller's buffer, untouched until the
 * event (AKN-0405): selected again (same UID), every Type 2 page read; an
 * identification-only tag dumps no pages. Returns at once; AKN_SYS_NFC
 * DUMP_DONE or DUMP_FAILED follows. AKN_ERR_STATE while not polling or
 * without a tag, AKN_ERR_BUSY while a dump or write is pending.
 */
akn_err_t akn_nfc_request_dump(nfc_dump_t *out);
akn_err_t akn_nfc_dump_result(void);

/*
 * MIFARE Classic on the RC522 (AKN-0013, ADR-0054): Crypto1 is done by the
 * chip (MFAuthent), the default key dictionary and block geometry by
 * mifare.c. Only the RC522 path supports it; akn_nfc_mifare_supported()
 * says so (false on PN532). Callers confirm with the user first.
 *
 * Dump: dictionary-authenticates every sector of the present Classic tag and
 * reads its blocks into *out (caller's buffer, filled by the NFC task).
 * Returns at once; MIFARE_DONE or MIFARE_FAILED follows, then the tag is read
 * again. AKN_ERR_STATE while not polling or without a Classic tag,
 * AKN_ERR_BUSY while any operation is pending.
 */
akn_err_t akn_nfc_request_mifare_dump(mifare_dump_t *out);
akn_err_t akn_nfc_mifare_dump_result(void);

/*
 * Reads 16 bytes from one block of the present Classic tag (same UID checked
 * before the read; its sector is authenticated with the dictionary) into
 * *out (caller's buffer, filled by the NFC task). Returns at once;
 * MIFARE_DONE or MIFARE_FAILED follows. Same state/busy errors; a trailer is
 * readable like any other block.
 */
akn_err_t akn_nfc_mifare_read_block(uint8_t block, uint8_t out[MIFARE_BLOCK_BYTES]);
akn_err_t akn_nfc_mifare_read_result(void);

/*
 * Writes 16 bytes to one block of the present Classic tag (same UID checked
 * before the write; its sector is authenticated with the dictionary). A
 * sector trailer write is refused with AKN_ERR_NOT_SUPPORTED unless the
 * caller passes trailer_armed true after an explicit confirmation. Returns at
 * once; MIFARE_DONE or MIFARE_FAILED follows. Same state/busy errors.
 */
akn_err_t akn_nfc_mifare_write_block(uint8_t block, const uint8_t data[MIFARE_BLOCK_BYTES],
                                     bool trailer_armed);
akn_err_t akn_nfc_mifare_write_result(void);
bool akn_nfc_mifare_supported(void);
