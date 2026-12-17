/*
 * fake_rc522.h — a test-only NXP MFRC522 as seen through its registers (AKN-1603,
 * ADR-0045). Pure C, linked by the host tests only; never by any firmware image (esp-emu
 * models no RC522, so the emulator keeps the PN532 path).
 *
 * It models what the driver touches: CommandReg (Idle, Transceive, SoftReset, MFAuthent),
 * ComIrqReg (Set1 semantics), ErrorReg, Status2Reg's Crypto1On bit, the 64-byte FIFO and
 * FIFOLevelReg, BitFramingReg (TxLastBits, RxAlign, StartSend), ControlReg's RxLastBits,
 * CollReg (ValuesAfterColl, CollPos), TxControlReg's antenna bits and VersionReg. Behind
 * the antenna sit up to two simulated ISO/IEC 14443-3 type A tags (fake_tag_t, shared with
 * the fake PN532's catalogue): IDLE / READY / ACTIVE / HALT, REQA and WUPA, bit-oriented
 * anticollision and select over cascade levels 1..3 with BCC and cascade tag, CRC_A both
 * ways, HLTA, and for Type 2 tags READ, WRITE (4-bit ACK) and GET_VERSION; for MIFARE
 * Classic tags MFAuthent (Key A/B against per-sector keys, Crypto1On in Status2Reg),
 * authenticated READ 0x30 and WRITE 0xA0 (command ACK then 16 data bytes ACK); everything
 * else is a 4-bit NAK. Its CRC_A and bit handling are written independently of akn_nfc's.
 * RF and analogue behaviour, and the chip's timer, are not modelled: a frame nobody
 * answers sets TimerIRq at once.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "fake_pn532.h"
#include "akn_err.h"

typedef enum {
    FAKE_RC522_NONE = 0,
    FAKE_RC522_BUS_ERROR, /* register accesses fail (counted per access) */
    FAKE_RC522_ABSENT,    /* nothing on the wires: reads 0x00, writes lost (per access) */
    FAKE_RC522_FLOATING,  /* nothing on a pulled-up MISO: reads 0xFF, writes lost */
    FAKE_RC522_STUCK,     /* a Transceive never finishes: no IRQ bit ever (per frame) */
    FAKE_RC522_BAD_CRC,   /* a tag's reply arrives with its CRC_A corrupted (per frame) */
    FAKE_RC522_PARITY,    /* ErrorReg reports a parity error (per frame) */
    FAKE_RC522_FAULT_COUNT
} fake_rc522_fault_t;

typedef struct {
    uint32_t transceives;  /* frames sent */
    uint32_t mfauthent;    /* CommandReg writes of MFAuthent (0x0E) */
    uint32_t other_cmds;   /* CommandReg writes of any command the driver never needs */
    uint32_t wupa;         /* WUPA short frames */
    uint32_t anticoll;     /* ANTICOLLISION frames */
    uint32_t selects;      /* SELECT frames */
    uint32_t hlta;         /* HLTA frames */
    uint32_t tag_frames;   /* frames to an ACTIVE tag, HLTA excluded */
    uint32_t bad_crc_in;   /* frames whose CRC_A was wrong (ignored by the tag) */
    uint32_t field_on_cnt; /* times the antenna was switched on */
    bool field;            /* antenna on */
    uint32_t writes;       /* Type 2 WRITE commands seen */
    uint16_t write_page[FAKE_MAX_WRITES];
    uint32_t mfauthent_ok;   /* MFAuthent accepted the key */
    uint32_t mfauthent_fail; /* MFAuthent rejected the key */
    uint32_t classic_reads;  /* authenticated Classic READ commands */
    uint32_t classic_writes; /* authenticated Classic WRITE commands */
    uint8_t classic_write_block[FAKE_MAX_WRITES];
} fake_rc522_stats_t;

#define FAKE_RC522_MAX_SECTORS 40u
#define FAKE_RC522_MAX_BLOCKS  256u

/* Power-on state with VersionReg = version: no tag, no fault, field off. */
void fake_rc522_reset(uint8_t version);
/* f for the next `times` occurrences (-1: until another call; FAKE_RC522_NONE clears). */
void fake_rc522_fault(fake_rc522_fault_t f, int times);
void fake_rc522_tag(const fake_tag_t *t);         /* copied; NULL: the field is empty */
void fake_rc522_second_tag(const fake_tag_t *t);  /* another tag beside it; NULL: none */
void fake_rc522_vanish_after(unsigned exchanges); /* the tag leaves after n more frames */
const fake_tag_t *fake_rc522_current_tag(void);   /* its memory, after writes; NULL: none */

/*
 * MIFARE Classic card behind the antenna (used when the placed tag's SAK is Classic Mini/1K/4K).
 * On placement every sector key starts FFFFFFFFFFFF Key A and Key B and every block holds
 * its own index pattern (block*16 + byte). Tests override keys/blocks after placing the tag.
 */
void fake_rc522_classic_set_key(uint8_t sector, bool key_b, const uint8_t key[6]);
void fake_rc522_classic_set_block(uint8_t block, const uint8_t data[16]);
const uint8_t *fake_rc522_classic_block(uint8_t block);

/* Register-shaped: what the driver's io write / read to a register does. */
akn_err_t fake_rc522_write(uint8_t reg, const uint8_t *buf, size_t len);
akn_err_t fake_rc522_read(uint8_t reg, uint8_t *buf, size_t len);

const fake_rc522_stats_t *fake_rc522_stats(void);
