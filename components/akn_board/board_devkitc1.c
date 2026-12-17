/*
 * board_devkitc1.c — ESP32-S3-DevKitC-1 pin map (AKN_BOARD_DEVKITC1, the
 * default and the simulated board). Pin values are normative per HARDWARE.md
 * §2 — this is their only home in the firmware (AGENTS.md). akn_board_init()
 * is board_init.c, shared with the breadboard kit (board_devkitc1_kit.c).
 *
 * L0: depends only on akn_err.h and sdkconfig (ARCHITECTURE.md §2).
 */
#include "akn_board.h"
#include "sdkconfig.h"

static const akn_board_pins_t s_pins = {
    .sclk = 12,
    .mosi = 11,
    .miso = 13,
    .tft_cs = 10,
    .tft_dc = 9,
    .tft_rst = 14,
    .tft_bl = 21,
    .tft_sclk = -1, /* the panel shares SPI2 */
    .tft_mosi = -1,
    .nfc_spi_cs = -1, /* the PN532 is on I2C; no RC522 */
    .nfc_spi_rst = -1,
    .key = {4, 5, 6, 7, 15, 16}, /* UP DOWN LEFT RIGHT OK BACK */
    .buzzer = 17,
    .led_status = 18,
    .sd_cs = 8,
    .i2c_sda = 1,
    .i2c_scl = 2,
    .ir_tx = 47,       /* HARDWARE.md §2.2; AKN-0303 */
    .ir_rx = 48,       /* also the DevKitC-1 v1.0 RGB LED: cosmetic flicker only */
    .lab_uart_tx = 38, /* HARDWARE.md §2.2, §2.4; AKN-0701: a lab pin, always offered */
    .lab_uart_rx = 39,
    .lab_uart_level_mv = AKN_BOARD_LAB_UART_LEVEL_3V3, /* 3.3 V TTL only */
    .tft_spi_hz = CONFIG_AKN_DISPLAY_SPI_HZ,
    /* HARDWARE.md §6, ADR-0021 §5: slot 1 is identification only, and MOD_EN has
     * no GPIO, until the V1 board allocates them. */
    .module =
        {
            {.cs = 40, .irq0 = 41, .irq1 = 42, .en = -1, .eeprom_addr = 0x50},
            {.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1, .eeprom_addr = 0x51},
        },
};

const akn_board_pins_t *akn_board_pins(void)
{
    return &s_pins;
}

const char *akn_board_name(void)
{
    return "devkitc1";
}
