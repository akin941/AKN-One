/*
 * rc522.h — private to stark_nfc: the NXP MFRC522 ("RC522") driver (STARK-1603, ADR-0045;
 * NXP MFRC522 data sheet rev. 3.9, ISO/IEC 14443-3). Pure: it reaches the chip only through
 * the register-level io it is given — the SPI port on the target, the fake MFRC522 in tests.
 *
 * It does what the PN532 does for stark_nfc and nothing more: one 106 kbit/s type A target
 * woken (WUPA), the standard bit-oriented anticollision and select over cascade levels 1..3,
 * frames with CRC_A to the selected tag, HLTA. CRC_A is computed here in software (the
 * chip's CRC coprocessor is not used), so the frames are host-tested byte for byte.
 *
 * SECURITY_SCOPE §2/§3, ADR-0020 §5: there is no MIFARE Classic authentication — the
 * MFAuthent command (0x0E) is never written, no key is ever handled, the Crypto1 unit is
 * never switched on — and no UID changing or card emulation. MIFARE Classic and ISO-DEP
 * tags are identified from ATQA/SAK/UID only, exactly as on the PN532 path.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nfc_types.h"
#include "stark_err.h"

/* Registers (data sheet §9.2) */
#define RC522_REG_COMMAND     0x01u
#define RC522_REG_COM_IEN     0x02u
#define RC522_REG_COM_IRQ     0x04u
#define RC522_REG_DIV_IRQ     0x05u
#define RC522_REG_ERROR       0x06u
#define RC522_REG_STATUS2     0x08u
#define RC522_REG_FIFO_DATA   0x09u
#define RC522_REG_FIFO_LEVEL  0x0Au
#define RC522_REG_CONTROL     0x0Cu
#define RC522_REG_BIT_FRAMING 0x0Du
#define RC522_REG_COLL        0x0Eu
#define RC522_REG_MODE        0x11u
#define RC522_REG_TX_MODE     0x12u
#define RC522_REG_RX_MODE     0x13u
#define RC522_REG_TX_CONTROL  0x14u
#define RC522_REG_TX_ASK      0x15u
#define RC522_REG_MOD_WIDTH   0x24u
#define RC522_REG_T_MODE      0x2Au
#define RC522_REG_T_PRESCALER 0x2Bu
#define RC522_REG_T_RELOAD_HI 0x2Cu
#define RC522_REG_T_RELOAD_LO 0x2Du
#define RC522_REG_VERSION     0x37u

/* Commands (data sheet §10.3). MFAuthent (0x0E) is deliberately not named. */
#define RC522_CMD_IDLE        0x00u
#define RC522_CMD_TRANSCEIVE  0x0Cu
#define RC522_CMD_SOFT_RESET  0x0Fu

/* Bits */
#define RC522_POWER_DOWN      0x10u /* CommandReg */
#define RC522_IRQ_RX          0x20u /* ComIrqReg */
#define RC522_IRQ_IDLE        0x10u
#define RC522_IRQ_ERR         0x02u
#define RC522_IRQ_TIMER       0x01u
#define RC522_IRQ_CLEAR_ALL   0x7Fu /* Set1 = 0: the bits written 1 are cleared */
#define RC522_ERR_RESERVED    0x20u /* ErrorReg bit 5: always 0 on a chip that answers */
#define RC522_ERR_BUF_OVFL    0x10u /* ErrorReg */
#define RC522_ERR_COLL        0x08u
#define RC522_ERR_CRC         0x04u
#define RC522_ERR_PARITY      0x02u
#define RC522_ERR_PROTOCOL    0x01u
#define RC522_FIFO_FLUSH      0x80u /* FIFOLevelReg */
#define RC522_START_SEND      0x80u /* BitFramingReg */
#define RC522_COLL_POS_NONE   0x20u /* CollReg CollPosNotValid */
#define RC522_COLL_KEEP       0x80u /* CollReg ValuesAfterColl */
#define RC522_TX_RF_ON        0x03u /* TxControlReg Tx1RFEn | Tx2RFEn */
#define RC522_FIFO_SIZE       64u

/* ISO/IEC 14443-3 type A */
#define RC522_PICC_WUPA       0x52u /* a 7-bit short frame; wakes IDLE and HALT tags */
#define RC522_PICC_SEL_CL1    0x93u
#define RC522_PICC_SEL_CL2    0x95u
#define RC522_PICC_SEL_CL3    0x97u
#define RC522_PICC_HLTA       0x50u
#define RC522_CASCADE_TAG     0x88u
#define RC522_SAK_CASCADE     0x04u /* the UID is not complete yet */
#define RC522_ACK             0x0Au /* a 4-bit Type 2 ACK; anything else is a NAK */

#define RC522_CHIP_TIMEOUT_MS 50u /* the chip itself never finished: longer than its timer */
#define RC522_SPINS           32u /* register polls before the driver starts to sleep 1 ms */
#define RC522_RESET_MS        50u /* the soft reset's oscillator start-up, with margin */
#define RC522_FRAME_MAX       18u /* the longest reply: READ, 16 bytes + CRC_A */

/*
 * Register-level access. Writes and reads to RC522_REG_FIFO_DATA move len bytes through
 * the FIFO in one burst; every other register is accessed one byte at a time.
 */
typedef struct {
    stark_err_t (*write)(void *ctx, uint8_t reg, const uint8_t *buf, size_t len);
    stark_err_t (*read)(void *ctx, uint8_t reg, uint8_t *buf, size_t len);
    uint32_t (*now_ms)(void *ctx);
    void (*delay_ms)(void *ctx, uint32_t ms);
    void *ctx;
} rc522_io_t;

typedef struct {
    uint32_t no_answer;       /* the chip's timer ran out: no tag answered */
    uint32_t chip_timeouts;   /* the chip never finished a command (RC522_CHIP_TIMEOUT_MS) */
    uint32_t crc_errors;      /* a reply whose CRC_A did not match */
    uint32_t collisions;      /* bit collisions resolved during anticollision */
    uint32_t protocol_errors; /* parity, framing, FIFO overflow, BCC */
    uint32_t bus_errors;      /* the transport failed */
} rc522_stats_t;

typedef struct {
    rc522_io_t io;
    rc522_stats_t stats;
    uint8_t version; /* VersionReg at detection */
} rc522_t;

void rc522_bind(rc522_t *d, const rc522_io_t *io);

/* CRC_A (ISO/IEC 14443-3 Annex B): preset 0x6363, reflected polynomial 0x8408, no final
 * XOR. The low byte is sent first. */
uint16_t rc522_crc_a(const uint8_t *data, size_t n);

/* VersionReg values accepted: 0x91 / 0x92 (MFRC522 v1.0 / v2.0) and the common clones
 * 0x88, 0x12 and 0xB2. */
bool rc522_version_known(uint8_t version);

/*
 * Module detection: soft reset, VersionReg, then the timer (25 ms reply timeout), 100 % ASK,
 * CRC preset 6363 and the field off. STARK_ERR_NOT_FOUND when VersionReg reads 0x00 or
 * 0xFF (nothing on the wires), STARK_ERR_NOT_SUPPORTED for another value (*version says
 * which), otherwise the transport's error.
 */
stark_err_t rc522_detect(rc522_t *d, uint8_t *version);

/* Is the chip detected earlier still there (VersionReg unchanged)? STARK_ERR_NOT_FOUND if
 * not. */
stark_err_t rc522_present(rc522_t *d);

/* The antenna drivers (the RF field) on or off. */
stark_err_t rc522_field(rc522_t *d, bool on);

/*
 * WUPA, then anticollision and select over every cascade level: *found and the tag's UID
 * (4, 7 or 10 bytes), ATQA (as the PN532 reports SENS_RES: the second byte received first)
 * and final SAK. RF trouble — no answer, a corrupt reply, a BCC mismatch, a collision that
 * cannot be resolved — is "no tag" (*found false, STARK_OK), as the PN532 reports a failed
 * activation; transport and chip errors are returned.
 */
stark_err_t rc522_activate(rc522_t *d, bool *found, nfc_tag_t *tag);

/*
 * One frame to the selected tag, CRC_A appended; the reply's CRC_A checked and stripped.
 * A 4-bit ACK is a reply of 0 bytes. STARK_ERR_NOT_FOUND when the tag did not answer,
 * STARK_ERR_IO for a NAK, a CRC error, a corrupt or too long reply (more than cap bytes);
 * transport and chip errors as returned. n <= RC522_FRAME_MAX - 2, cap <= RC522_FRAME_MAX.
 */
stark_err_t rc522_exchange(rc522_t *d, const uint8_t *cmd, size_t n, uint8_t *out, size_t cap,
                           size_t *got);

/* HLTA: a tag that hears it answers nothing and stays halted until the next WUPA. */
void rc522_halt(rc522_t *d);
