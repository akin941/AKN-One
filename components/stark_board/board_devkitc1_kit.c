/*
 * board_devkitc1_kit.c — the ESP32-S3-DevKitC-1 breadboard kit's pin map
 * (STARK_BOARD_DEVKITC1_KIT, ADR-0045): a GMT130 240x240 ST7789 panel without
 * CS on a bus of its own (SPI3_HOST), an RC522 and the SD module on SPI2, no
 * module connector. Pin values are normative per HARDWARE.md §2.5 — this is
 * their only home in the firmware (AGENTS.md). stark_board_init() is
 * board_init.c, shared with the default board.
 *
 * L0: depends only on stark_err.h and sdkconfig (ARCHITECTURE.md §2).
 */
#include "stark_board.h"
#include "sdkconfig.h"

static const stark_board_pins_t s_pins = {
    .sclk = 12, /* SPI2: SD + RC522 */
    .mosi = 11,
    .miso = 13,
    .tft_cs = -1, /* CS tied low on the GMT130 module: SPI mode 3 */
    .tft_dc = 9,
    .tft_rst = 14,
    .tft_bl = 21,
    .tft_sclk = 10, /* SPI3_HOST, the panel's own bus (no MISO) */
    .tft_mosi = 3,
    .nfc_spi_cs = 40,            /* RC522 SDA/SS */
    .nfc_spi_rst = 41,           /* RC522 RST, active low: held high to run */
    .key = {4, 5, 6, 7, 15, 16}, /* UP DOWN LEFT RIGHT OK BACK */
    .buzzer = 17,
    .led_status = 18,
    .sd_cs = 8,
    .i2c_sda = 1, /* nothing on it in the kit; kept for a PN532 or lab I2C */
    .i2c_scl = 2,
    .ir_tx = 47,
    .ir_rx = 48,
    .lab_uart_tx = 38,
    .lab_uart_rx = 39,
    .tft_spi_hz = CONFIG_STARK_DISPLAY_SPI_HZ,
    /* No module connector and no ID EEPROMs on the kit. */
    .module =
        {
            {.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1, .eeprom_addr = 0x50},
            {.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1, .eeprom_addr = 0x51},
        },
};

const stark_board_pins_t *stark_board_pins(void)
{
    return &s_pins;
}

const char *stark_board_name(void)
{
    return "devkitc1-kit";
}
