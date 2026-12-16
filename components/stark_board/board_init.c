/*
 * board_init.c — stark_board_init() and the shared I2C bus for every
 * DevKitC-1 board variant. The pin table comes from the variant's own file
 * (board_devkitc1.c or board_devkitc1_kit.c, selected by Kconfig in
 * CMakeLists.txt) through stark_board_pins(); no GPIO number is written here.
 *
 * L0: depends only on ESP-IDF and stark_err.h (freestanding — see
 * ARCHITECTURE.md §2). Deliberately does not use stark_log: this file logs
 * nothing itself, it only returns stark_err_t; the caller (main.c) decides
 * what to log and what "a wiring mistake must not be subtle" (TASKS.md
 * STARK-0006) means in practice, since no panic/halt facility has an
 * owner yet.
 */
#include "stark_board.h"
#include "driver/gpio.h"
#include "driver/i2c_master.h"
#include "driver/spi_master.h"
#include "esp_err.h"
#include "sdkconfig.h"

/*
 * One render band of the panel, in bytes: the panel's logical width (from
 * stark_display's panel choice) times CONFIG_STARK_DISPLAY_BAND_H lines of
 * RGB565. Both Kconfig symbols are stark_display's (ARCHITECTURE.md §9);
 * spi_bus_initialize() below needs the byte count before the panel exists.
 */
#define STARK_BOARD_SPI_MAX_TRANSFER_SZ                                                            \
    (CONFIG_STARK_DISPLAY_WIDTH * CONFIG_STARK_DISPLAY_BAND_H * 2)

static i2c_master_bus_handle_t s_i2c;

struct i2c_master_bus_t *stark_board_i2c_bus(void)
{
    return s_i2c;
}

/* An SPI2 chip select nobody has claimed yet: a pull-up keeps its device deselected. */
static esp_err_t pull_up_cs(int gpio)
{
    gpio_config_t cs_cfg = {
        .pin_bit_mask = 1ULL << gpio,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    return gpio_config(&cs_cfg);
}

stark_err_t stark_board_init(void)
{
    const stark_board_pins_t *pins = stark_board_pins();
    stark_err_t verr = stark_board_validate(pins);
    if (verr != STARK_OK) {
        return verr;
    }

    gpio_config_t led_cfg = {
        .pin_bit_mask = 1ULL << pins->led_status,
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    esp_err_t err = gpio_config(&led_cfg);
    if (err != ESP_OK) {
        return STARK_ERR_IO;
    }

    uint64_t key_mask = 0;
    for (int i = 0; i < STARK_KEY_COUNT; i++) {
        key_mask |= (1ULL << pins->key[i]);
    }
    gpio_config_t key_cfg = {
        .pin_bit_mask = key_mask,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    err = gpio_config(&key_cfg);
    if (err != ESP_OK) {
        return STARK_ERR_IO;
    }

    /* The microSD shares SPI2 (HARDWARE.md §2.3): until stark_storage claims
     * its CS, a pull-up keeps the card deselected so it ignores the panel's
     * traffic instead of seeing a floating chip select. */
    if (pins->sd_cs >= 0 && pull_up_cs(pins->sd_cs) != ESP_OK) {
        return STARK_ERR_IO;
    }

    /* The same for module chip selects: a module ignores panel and SD traffic
     * from boot, before any driver claims its slot (STARK-0503). */
    for (int i = 0; i < STARK_BOARD_MODULE_SLOTS; i++) {
        if (pins->module[i].cs >= 0 && pull_up_cs(pins->module[i].cs) != ESP_OK) {
            return STARK_ERR_IO;
        }
    }

    /* The same for an RC522 on SPI2 (HARDWARE.md §2.5); its active-low reset is
     * held high from boot so the reader runs when stark_nfc probes it. The level
     * is latched before the pad becomes an output, so it never pulses low. */
    if (pins->nfc_spi_cs >= 0 && pull_up_cs(pins->nfc_spi_cs) != ESP_OK) {
        return STARK_ERR_IO;
    }
    if (pins->nfc_spi_rst >= 0) {
        if (gpio_set_level(pins->nfc_spi_rst, 1) != ESP_OK) {
            return STARK_ERR_IO;
        }
        gpio_config_t rst_cfg = {
            .pin_bit_mask = 1ULL << pins->nfc_spi_rst,
            .mode = GPIO_MODE_OUTPUT,
            .pull_up_en = GPIO_PULLUP_DISABLE,
            .pull_down_en = GPIO_PULLDOWN_DISABLE,
            .intr_type = GPIO_INTR_DISABLE,
        };
        if (gpio_config(&rst_cfg) != ESP_OK) {
            return STARK_ERR_IO;
        }
    }

    spi_bus_config_t buscfg = {
        .mosi_io_num = pins->mosi,
        .miso_io_num = pins->miso,
        .sclk_io_num = pins->sclk,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = STARK_BOARD_SPI_MAX_TRANSFER_SZ,
    };
    err = spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO);
    if (err != ESP_OK) {
        return STARK_ERR_IO;
    }

    /* A panel with a bus of its own (ADR-0045: the kit's CS-less ST7789) gets
     * SPI3_HOST, write-only, sized for one band like SPI2. The default board's
     * panel shares SPI2 and this bus is never initialised. */
    if (pins->tft_sclk >= 0) {
        spi_bus_config_t tft_buscfg = {
            .mosi_io_num = pins->tft_mosi,
            .miso_io_num = -1,
            .sclk_io_num = pins->tft_sclk,
            .quadwp_io_num = -1,
            .quadhd_io_num = -1,
            .max_transfer_sz = STARK_BOARD_SPI_MAX_TRANSFER_SZ,
        };
        err = spi_bus_initialize(SPI3_HOST, &tft_buscfg, SPI_DMA_CH_AUTO);
        if (err != ESP_OK) {
            return STARK_ERR_IO;
        }
    }

    /* NOTE: the internal pull-ups are weak (~45 kOhm); breakout modules such as
     * the PN532's carry their own. The board's pull-ups and the bus waveform
     * are V1 checks (ROADMAP V1 exit 10). */
    if (pins->i2c_sda >= 0 && pins->i2c_scl >= 0 && s_i2c == NULL) {
        i2c_master_bus_config_t i2c_cfg = {
            .i2c_port = I2C_NUM_0,
            .sda_io_num = pins->i2c_sda,
            .scl_io_num = pins->i2c_scl,
            .clk_source = I2C_CLK_SRC_DEFAULT,
            .glitch_ignore_cnt = 7,
            .flags.enable_internal_pullup = true,
        };
        if (i2c_new_master_bus(&i2c_cfg, &s_i2c) != ESP_OK) {
            return STARK_ERR_IO;
        }
    }

    return STARK_OK;
}
