/*
 * board_devkitc1_kit.c — the ESP32-S3-DevKitC-1 breadboard kit's pin map
 * (AKN_BOARD_DEVKITC1_KIT, ADR-0045): a GMT130 240x240 ST7789 panel without
 * CS on a bus of its own (SPI3_HOST), an RC522 and the SD module on SPI2, no
 * module connector. Pin values are normative per HARDWARE.md §2.5 — this is
 * their only home in the firmware (AGENTS.md). akn_board_init() is
 * board_init.c, shared with the default board.
 *
 * L0: depends only on akn_err.h and sdkconfig (ARCHITECTURE.md §2).
 */
#include "akn_board.h"
#include "sdkconfig.h"

static const akn_board_pins_t s_pins = {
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
    .lab_uart_tx = 38, /* 3.3 V TTL only: the CP2102 adapter is level-checked */
    .lab_uart_rx = 39,
    .lab_uart_level_mv = AKN_BOARD_LAB_UART_LEVEL_3V3,
    .tft_spi_hz = CONFIG_AKN_DISPLAY_SPI_HZ,
    /* No module connector and no ID EEPROMs on the kit: eeprom_addr 0 means none,
     * so nothing on the shared I2C bus is refused as a module descriptor. */
    .module =
        {
            {.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1, .eeprom_addr = 0},
            {.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1, .eeprom_addr = 0},
        },
};

const akn_board_pins_t *akn_board_pins(void)
{
    return &s_pins;
}

const char *akn_board_name(void)
{
    return "devkitc1-kit";
}
