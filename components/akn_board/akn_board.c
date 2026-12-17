/*
 * akn_board.c — board-agnostic pin validation.
 * Pure C, no ESP-IDF dependency: host-testable. Concrete board variants
 * (e.g. board_devkitc1.c) own the actual pin table and akn_board_init().
 */
#include "akn_board.h"
#include <stdbool.h>
#include <stddef.h>

akn_err_t akn_board_validate(const akn_board_pins_t *pins)
{
    if (pins == NULL) {
        return AKN_ERR_INVALID_ARG;
    }

    /* Every scalar/array pin field, upper-bounded generously. */
    /* A panel bus of its own needs both lines; a panel without CS needs that bus (ADR-0045). */
    if ((pins->tft_sclk == -1) != (pins->tft_mosi == -1)) {
        return AKN_ERR_INVALID_ARG;
    }
    if (pins->tft_cs == -1 && pins->tft_sclk == -1) {
        return AKN_ERR_INVALID_ARG;
    }
    /* The lab pins are 3.3 V TTL only (HARDWARE.md §2.4): a map that wires them
     * at any other level (5 V) is refused rather than driven. */
    if ((pins->lab_uart_tx != -1 || pins->lab_uart_rx != -1) &&
        pins->lab_uart_level_mv != AKN_BOARD_LAB_UART_LEVEL_3V3) {
        return AKN_ERR_NOT_SUPPORTED;
    }

    int assigned[7 + 4 + AKN_KEY_COUNT + 9 + 4 * AKN_BOARD_MODULE_SLOTS];
    int count = 0;

#define AKN_BOARD_COLLECT(pin)                                                                   \
    do {                                                                                           \
        if ((pin) != -1) {                                                                         \
            assigned[count++] = (pin);                                                             \
        }                                                                                          \
    } while (0)

    AKN_BOARD_COLLECT(pins->sclk);
    AKN_BOARD_COLLECT(pins->mosi);
    AKN_BOARD_COLLECT(pins->miso);
    AKN_BOARD_COLLECT(pins->tft_cs);
    AKN_BOARD_COLLECT(pins->tft_dc);
    AKN_BOARD_COLLECT(pins->tft_rst);
    AKN_BOARD_COLLECT(pins->tft_bl);
    AKN_BOARD_COLLECT(pins->tft_sclk);
    AKN_BOARD_COLLECT(pins->tft_mosi);
    AKN_BOARD_COLLECT(pins->nfc_spi_cs);
    AKN_BOARD_COLLECT(pins->nfc_spi_rst);
    for (int i = 0; i < AKN_KEY_COUNT; i++) {
        AKN_BOARD_COLLECT(pins->key[i]);
    }
    AKN_BOARD_COLLECT(pins->buzzer);
    AKN_BOARD_COLLECT(pins->led_status);
    AKN_BOARD_COLLECT(pins->sd_cs);
    AKN_BOARD_COLLECT(pins->i2c_sda);
    AKN_BOARD_COLLECT(pins->i2c_scl);
    AKN_BOARD_COLLECT(pins->ir_tx);
    AKN_BOARD_COLLECT(pins->ir_rx);
    AKN_BOARD_COLLECT(pins->lab_uart_tx);
    AKN_BOARD_COLLECT(pins->lab_uart_rx);
    for (int i = 0; i < AKN_BOARD_MODULE_SLOTS; i++) {
        AKN_BOARD_COLLECT(pins->module[i].cs);
        AKN_BOARD_COLLECT(pins->module[i].irq0);
        AKN_BOARD_COLLECT(pins->module[i].irq1);
        AKN_BOARD_COLLECT(pins->module[i].en);
    }

#undef AKN_BOARD_COLLECT

    /* Collision: no two assigned pins may share a GPIO number. */
    for (int i = 0; i < count; i++) {
        for (int j = i + 1; j < count; j++) {
            if (assigned[i] == assigned[j]) {
                return AKN_ERR_INVALID_ARG;
            }
        }
    }

    /* Reserved ranges: 26-37 (flash/PSRAM), 19-20 (USB), 43-46 (UART0 +
     * strapping). See akn_board.h and TASKS.md AKN-0006. */
    for (int i = 0; i < count; i++) {
        int p = assigned[i];
        bool reserved = (p >= 26 && p <= 37) || (p >= 19 && p <= 20) || (p >= 43 && p <= 46);
        if (reserved) {
            return AKN_ERR_NOT_SUPPORTED;
        }
    }

    return AKN_OK;
}

/* ---- Pin safety (AKN-0701, ADR-0023 §3) ----------------------------------- */

/* The ESP32-S3's GPIO numbers; anything outside is RESERVED without being looked up. */
#define AKN_BOARD_GPIO_MAX 48

/* NOTE: board-neutral names. Slot 0's lines are SUBGHZ_CS, SUBGHZ_GDO0 and SUBGHZ_GDO2 in
 * HARDWARE.md §2.2, but a lab tool offers them as the slot's generic wires. */
static const char *const k_slot_line_names[AKN_BOARD_MODULE_SLOTS][3] = {
    {"MOD0_CS", "MOD0_IRQ0", "MOD0_IRQ1"},
    {"MOD1_CS", "MOD1_IRQ0", "MOD1_IRQ1"},
};

size_t akn_board_lab_pins_of(const akn_board_pins_t *pins, akn_board_lab_pin_t *out,
                               size_t max)
{
    if (pins == NULL) {
        return 0;
    }
    size_t n = 0;

#define AKN_BOARD_OFFER(gpio_, name_, cls_, slot_)                                               \
    do {                                                                                           \
        if ((gpio_) >= 0 && (gpio_) <= AKN_BOARD_GPIO_MAX) {                                     \
            if (out != NULL && n < max) {                                                          \
                out[n] = (akn_board_lab_pin_t){(gpio_), (name_), (cls_), (slot_)};               \
            }                                                                                      \
            n++;                                                                                   \
        }                                                                                          \
    } while (0)

    AKN_BOARD_OFFER(pins->lab_uart_tx, "LAB_UART_TX", AKN_PIN_LAB, -1);
    AKN_BOARD_OFFER(pins->lab_uart_rx, "LAB_UART_RX", AKN_PIN_LAB, -1);
    for (int i = 0; i < AKN_BOARD_MODULE_SLOTS; i++) {
        AKN_BOARD_OFFER(pins->module[i].cs, k_slot_line_names[i][0], AKN_PIN_SLOT, i);
        AKN_BOARD_OFFER(pins->module[i].irq0, k_slot_line_names[i][1], AKN_PIN_SLOT, i);
        AKN_BOARD_OFFER(pins->module[i].irq1, k_slot_line_names[i][2], AKN_PIN_SLOT, i);
    }
#undef AKN_BOARD_OFFER
    return n;
}

akn_pin_class_t akn_board_pin_class_of(const akn_board_pins_t *pins, int gpio, int *slot)
{
    if (slot != NULL) {
        *slot = -1;
    }
    akn_board_lab_pin_t tab[AKN_BOARD_LAB_PINS_MAX];
    size_t n = akn_board_lab_pins_of(pins, tab, AKN_BOARD_LAB_PINS_MAX);
    for (size_t i = 0; i < n; i++) {
        if (tab[i].gpio == gpio) {
            if (slot != NULL) {
                *slot = tab[i].slot;
            }
            return tab[i].cls;
        }
    }
    return AKN_PIN_RESERVED;
}

akn_pin_class_t akn_board_pin_class(int gpio, int *slot)
{
    return akn_board_pin_class_of(akn_board_pins(), gpio, slot);
}

size_t akn_board_lab_pins(akn_board_lab_pin_t *out, size_t max)
{
    return akn_board_lab_pins_of(akn_board_pins(), out, max);
}
