/*
 * stark_nfc_transport.h — L1: the only code on the bus for NFC
 * (TASKS.md STARK-0402, ADR-0020 §2). The PN532 answers at 7-bit address
 * 0x24 on stark_board_i2c_bus(); an MFRC522 ("RC522", STARK-1603, ADR-0045)
 * sits on the shared SPI2 bus at stark_board_pins()->nfc_spi_cs. stark_nfc's
 * pure drivers reach the chips only through these calls.
 *
 * Errors: an address NACK (nothing there) is STARK_ERR_NOT_FOUND, a bus
 * timeout STARK_ERR_TIMEOUT, anything else STARK_ERR_IO;
 * STARK_ERR_NOT_SUPPORTED when the board has no I2C pins.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "stark_err.h"

stark_err_t stark_nfc_transport_open(void);
void stark_nfc_transport_close(void);
/* An address-only check, quiet on a NACK: is anything there? (STARK-0504) */
stark_err_t stark_nfc_transport_present(uint32_t timeout_ms);
stark_err_t stark_nfc_transport_write(const uint8_t *buf, size_t len, uint32_t timeout_ms);
stark_err_t stark_nfc_transport_read(uint8_t *buf, size_t len, uint32_t timeout_ms);

/*
 * The RC522 on SPI2 (mode 0, CONFIG_STARK_NFC_SPI_HZ). open attaches the device
 * (stark_board_init() has already driven nfc_spi_rst high); STARK_ERR_NOT_SUPPORTED when the board
 * has no nfc_spi_cs. write / read move len (1..64) bytes to / from one register — a burst through
 * the FIFO for FIFODataReg. A transfer failure is STARK_ERR_IO; SPI has no acknowledge, so "nothing
 * there" shows only in what is read (VersionReg).
 */
stark_err_t stark_nfc_transport_spi_open(void);
void stark_nfc_transport_spi_close(void);
stark_err_t stark_nfc_transport_spi_write(uint8_t reg, const uint8_t *buf, size_t len);
stark_err_t stark_nfc_transport_spi_read(uint8_t reg, uint8_t *buf, size_t len);
