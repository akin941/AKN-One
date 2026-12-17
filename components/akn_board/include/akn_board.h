/*
 * akn_board.h — L0, sole source of truth for hardware wiring.
 * Pin values are normative in HARDWARE.md §2; nothing outside this
 * component may name a GPIO (AGENTS.md).
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

/*
 * Number of physical keys on any AKN ONE board (UP DOWN LEFT RIGHT OK
 * BACK). This is a board-level hardware fact (how many key GPIOs the board
 * wires up), so it is owned here rather than in akn_input (which does
 * not exist yet). When akn_input's key enum is implemented, it must
 * reuse AKN_KEY_COUNT — e.g.
 *   _Static_assert(AKN_KEY_COUNT == AKN_KEY_BACK + 1, "...");
 * — rather than redefine it, so the two can never silently drift apart.
 */
#define AKN_KEY_COUNT          6

#define AKN_BOARD_MODULE_SLOTS 2

/* The lab UART's logic level: 3.3 V TTL only. The lab pins are not 5 V tolerant
 * (HARDWARE.md §2.4); a pin map that names any other level is refused. */
#define AKN_BOARD_LAB_UART_LEVEL_3V3 3300

/* One module slot (HARDWARE.md §6); a line the board does not wire is -1. */
typedef struct {
    int cs, irq0, irq1, en;
    uint8_t eeprom_addr;
} akn_board_module_slot_t;

typedef struct {
    int sclk, mosi, miso;                /* shared SPI2 bus */
    int tft_cs, tft_dc, tft_rst, tft_bl; /* tft_cs -1: a panel without CS (SPI mode 3, own bus) */
    int tft_sclk, tft_mosi;      /* >= 0: the panel has its own bus, SPI3_HOST; -1: shares SPI2 */
    int nfc_spi_cs, nfc_spi_rst; /* RC522 on the shared SPI2; -1 when absent */
    int key[AKN_KEY_COUNT];    /* UP DOWN LEFT RIGHT OK BACK */
    int buzzer, led_status;
    int sd_cs;            /* -1 when absent */
    int i2c_sda, i2c_scl; /* -1 when absent */
    int ir_tx, ir_rx; /* RMT TX -> IR LED driver, RMT RX <- 38 kHz demodulator; -1 when absent */
    int lab_uart_tx, lab_uart_rx; /* the lab UART pins, the lab's always-offered pins (§2.4); -1 */
    int lab_uart_level_mv;        /* AKN_BOARD_LAB_UART_LEVEL_3V3: 3.3 V TTL only, never 5 V */
    uint32_t tft_spi_hz;
    akn_board_module_slot_t module[AKN_BOARD_MODULE_SLOTS];
} akn_board_pins_t;

/* Returns the active board variant's pin map (selected by Kconfig). */
const akn_board_pins_t *akn_board_pins(void);

/* Returns the active board variant's name, e.g. "devkitc1". */
const char *akn_board_name(void);

struct i2c_master_bus_t; /* ESP-IDF's i2c_master_bus_handle_t points to one */

/*
 * The shared I2C master bus on I2C_SDA / I2C_SCL (HARDWARE.md §2.2: NFC now,
 * module ID EEPROMs and lab I2C later), created by akn_board_init() the way
 * SPI2 is. NULL before init or when the board has no I2C pins. Devices attach
 * with i2c_master_bus_add_device() in their own port files.
 */
struct i2c_master_bus_t *akn_board_i2c_bus(void);

/*
 * Configures the status LED as output, the six key GPIOs as inputs with
 * pull-ups, and initialises the shared SPI2 bus (and SPI3_HOST on
 * tft_sclk/tft_mosi when the panel has a bus of its own). Pulls every SPI2
 * chip select up and holds an RC522's reset line high. Does not touch the
 * panel.
 * Validates the pin map first (see akn_board_validate()) and returns
 * immediately on failure without touching any GPIO — it does not log and
 * it does not panic (no such facility has an owner yet; L0 must not
 * depend on akn_log — see ARCHITECTURE.md §2). The caller decides what
 * a failure means; see main.c.
 */
akn_err_t akn_board_init(void);

/*
 * Starts the status LED heartbeat: 1 Hz, 10 % duty (a 100 ms blink once a
 * second), driven by a periodic esp_timer — TASKS.md AKN-0008. Call once,
 * after akn_board_init() has returned AKN_OK (it configures the LED
 * pin as an output; this does not). The heartbeat keeps running after
 * app_main() returns. Returns AKN_ERR_STATE if already started, and
 * AKN_ERR_IO if the timer cannot be created or started — in that case no
 * timer is left behind, the LED is left off, and a later call may retry.
 * Logs nothing — the caller decides.
 */
akn_err_t akn_board_heartbeat_start(void);

/*
 * Holds the status LED steadily on while `on` (the heartbeat resumes after). The USB-HID
 * service sets it for the whole of a run, so typing is never invisible (ADR-0036 §4).
 */
void akn_board_led_busy(bool on);

/*
 * Pure validation: rejects a pin map where two assigned (non -1) pins
 * collide, or where any assigned pin falls in the reserved ranges
 * 26-37 (internal flash/PSRAM), 19-20 (USB D-/D+), 43-46 (UART0 console
 * + two strapping pins) — TASKS.md AKN-0006. Also AKN_ERR_INVALID_ARG
 * when only one of tft_sclk/tft_mosi is assigned, or when tft_cs is -1 on
 * a panel that shares SPI2 (a CS-less panel needs its own bus, ADR-0045).
 * A lab UART wired to anything other than 3.3 V TTL (lab_uart_level_mv !=
 * AKN_BOARD_LAB_UART_LEVEL_3V3) returns AKN_ERR_NOT_SUPPORTED: the pads are
 * not 5 V tolerant (ADR-0055). No ESP-IDF dependency — host-testable.
 */
akn_err_t akn_board_validate(const akn_board_pins_t *pins);

/* ---- Pin safety (AKN-0701, ADR-0023 §3, HARDWARE.md §2.4) ------------------
 *
 * Which GPIOs a lab tool may touch. The classification is derived from the pin
 * map (the lab UART pins and each module slot's CS and IRQ lines); no number is
 * written a second time. Pure: host-testable.
 */
typedef enum {
    AKN_PIN_RESERVED, /* never offered, in no mode, not even to read */
    AKN_PIN_LAB,      /* LAB_UART_TX / LAB_UART_RX: always offered */
    AKN_PIN_SLOT /* a module slot's MOD_CS, MOD_IRQ0, MOD_IRQ1: only while the slot is empty */
} akn_pin_class_t;

/* The lab can name at most the two UART pins and three lines of each slot. */
#define AKN_BOARD_LAB_PINS_MAX (2 + 3 * AKN_BOARD_MODULE_SLOTS)

typedef struct {
    int gpio;
    const char *name; /* "LAB_UART_TX", "MOD0_CS", ... */
    akn_pin_class_t cls;
    int slot; /* the module slot for AKN_PIN_SLOT, else -1 */
} akn_board_lab_pin_t;

/*
 * The class of a GPIO number in a pin map. AKN_PIN_RESERVED for every number the
 * map does not offer, including every number below 0 or above 48. For
 * AKN_PIN_SLOT, *slot (when not NULL) is the module slot; otherwise -1.
 */
akn_pin_class_t akn_board_pin_class_of(const akn_board_pins_t *pins, int gpio, int *slot);

/*
 * The offer table of a pin map in the order lab_uart_tx, lab_uart_rx, then each slot's
 * cs, irq0, irq1 (lines the board does not wire are omitted). Copies at most max entries
 * and returns how many exist (at most AKN_BOARD_LAB_PINS_MAX).
 */
size_t akn_board_lab_pins_of(const akn_board_pins_t *pins, akn_board_lab_pin_t *out,
                               size_t max);

/* The same for the active board's map (akn_board_pins()). */
akn_pin_class_t akn_board_pin_class(int gpio, int *slot);
size_t akn_board_lab_pins(akn_board_lab_pin_t *out, size_t max);

/* ---- Board facts used by the lab tools' guards (AKN-0019) -------------------
 *
 * Both are derived from the pin map alone, so a kit and the default board need no
 * special case in a lab tool's rules. Pure: host-testable.
 */

/*
 * True when module slot `slot` wires an ID EEPROM on the shared I2C bus. The kit
 * has no module connector and no ID EEPROMs (eeprom_addr is 0), so a foreign
 * device at 0x50/0x51 is never mistaken for one of its descriptors.
 */
static inline bool akn_board_module_has_eeprom(const akn_board_pins_t *pins, int slot)
{
    if (pins == NULL || slot < 0 || slot >= AKN_BOARD_MODULE_SLOTS) {
        return false;
    }
    return pins->module[slot].eeprom_addr != 0u;
}

/*
 * True when the board's NFC reader is a PN532 sharing the I2C bus (the default
 * board). False on the kit, whose RC522 is on SPI2: address 0x24 there is just
 * another device on the lab bus and is not refused as the NFC driver's.
 */
static inline bool akn_board_nfc_on_i2c(const akn_board_pins_t *pins)
{
    if (pins == NULL) {
        return false;
    }
    /* A board with an RC522 on SPI2 (nfc_spi_cs wired) has no I2C NFC reader; the
     * default board's PN532 is on the shared I2C bus (nfc_spi_cs is -1). */
    return pins->i2c_sda >= 0 && pins->i2c_scl >= 0 && pins->nfc_spi_cs < 0;
}
