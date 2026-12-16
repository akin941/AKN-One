/*
 * nfc_transport_spi.c — the MFRC522 ("RC522") on the shared SPI2 bus (stark_nfc_transport.h,
 * STARK-1603, ADR-0045). A legitimate SPI2 user (ARCHITECTURE §8): ESP-IDF's spi_master bus
 * lock keeps its transactions apart from the panel's and the SD card's. Target-only; it
 * includes spi_master.h and no other pin driver header (scripts/check.sh gpio-centralized).
 *
 * Address byte (MFRC522 data sheet §8.1.2.3): bit 7 = 1 read / 0 write, bits 6..1 the
 * register, bit 0 = 0. A burst read clocks the address once per byte and a final 0x00;
 * each byte arrives one byte later (§8.1.2.1).
 */
#include <string.h>
#include "driver/spi_master.h"
#include "sdkconfig.h"
#include "stark_board.h"
#include "stark_nfc_transport.h"

#define RC522_SPI_MAX 64u /* the FIFO */

static spi_device_handle_t s_spi;

static uint8_t addr(uint8_t reg, bool read)
{
    return (uint8_t)((read ? 0x80u : 0x00u) | ((reg & 0x3Fu) << 1));
}

static stark_err_t xfer(const uint8_t *tx, uint8_t *rx, size_t len)
{
    spi_transaction_t t;
    memset(&t, 0, sizeof t);
    t.length = len * 8u;
    t.tx_buffer = tx;
    t.rx_buffer = rx;
    return spi_device_polling_transmit(s_spi, &t) == ESP_OK ? STARK_OK : STARK_ERR_IO;
}

stark_err_t stark_nfc_transport_spi_open(void)
{
    if (s_spi != NULL) {
        return STARK_OK;
    }
    const stark_board_pins_t *p = stark_board_pins();
    if (p->nfc_spi_cs < 0) {
        return STARK_ERR_NOT_SUPPORTED;
    }
    /* NOTE: stark_board_init() pulls the CS up and drives RST high (GPIO lives only there);
     * the driver resets the chip with SoftReset (rc522_detect()). */
    const spi_device_interface_config_t cfg = {
        .clock_speed_hz = CONFIG_STARK_NFC_SPI_HZ,
        .mode = 0,
        .spics_io_num = p->nfc_spi_cs,
        .queue_size = 1,
    };
    if (spi_bus_add_device(SPI2_HOST, &cfg, &s_spi) != ESP_OK) {
        s_spi = NULL;
        return STARK_ERR_IO;
    }
    return STARK_OK;
}

void stark_nfc_transport_spi_close(void)
{
    if (s_spi != NULL) {
        (void)spi_bus_remove_device(s_spi);
        s_spi = NULL;
    }
}

stark_err_t stark_nfc_transport_spi_write(uint8_t reg, const uint8_t *buf, size_t len)
{
    if (s_spi == NULL) {
        return STARK_ERR_STATE;
    }
    if (buf == NULL || len == 0 || len > RC522_SPI_MAX) {
        return STARK_ERR_INVALID_ARG;
    }
    uint8_t tx[1 + RC522_SPI_MAX];
    tx[0] = addr(reg, false);
    memcpy(tx + 1, buf, len);
    return xfer(tx, NULL, len + 1u);
}

stark_err_t stark_nfc_transport_spi_read(uint8_t reg, uint8_t *buf, size_t len)
{
    if (s_spi == NULL) {
        return STARK_ERR_STATE;
    }
    if (buf == NULL || len == 0 || len > RC522_SPI_MAX) {
        return STARK_ERR_INVALID_ARG;
    }
    uint8_t tx[1 + RC522_SPI_MAX];
    uint8_t rx[1 + RC522_SPI_MAX];
    memset(tx, addr(reg, true), len);
    tx[len] = 0x00;
    STARK_CHECK_RET(xfer(tx, rx, len + 1u));
    memcpy(buf, rx + 1, len);
    return STARK_OK;
}
