/*
 * onewire.h — the 1-Wire protocol core (TASKS.md STARK-1103, ADR-0034 §4-5). Pure: the bus is
 * three callbacks (reset/presence, read a bit, write a bit), so the same code runs over the LF
 * module's line on the target and over a modelled bus on the host. Clean-room from Maxim's
 * 1-Wire documentation: the CRC-8 (x^8 + x^5 + x^4 + 1), the 64-bit ROM code and the Search ROM
 * algorithm of application note 187, and the DS18B20 datasheet's scratchpad.
 *
 * Read-only by construction: a command reaches the wire only through ow_command(), which sends
 * nothing outside a fixed table of read and convert commands; ow_match_rom() writes 0x55 and a
 * device's own address; the search writes its direction bits. There is no other way to write
 * a byte, so a memory or scratchpad write (0x4E, 0x48, 0x0F, ...) cannot be sent.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "stark_err.h"

#define OW_ROM_BYTES           8u

/* The only commands that may reach the wire (ADR-0034 §4). */
#define OW_CMD_READ_ROM        0x33u
#define OW_CMD_SEARCH_ROM      0xF0u
#define OW_CMD_MATCH_ROM       0x55u
#define OW_CMD_SKIP_ROM        0xCCu
#define OW_CMD_CONVERT_T       0x44u
#define OW_CMD_READ_SCRATCHPAD 0xBEu

#define OW_FAMILY_DS1990A      0x01u /* iButton serial number (also DS2401) */
#define OW_FAMILY_DS18S20      0x10u
#define OW_FAMILY_DS1822       0x22u
#define OW_FAMILY_DS18B20      0x28u
#define OW_FAMILY_DS2431       0x2Du

typedef struct {
    bool (*reset)(void *ctx);               /* true when a device answers with a presence pulse */
    bool (*read_bit)(void *ctx);            /* a read slot: the line's level */
    void (*write_bit)(void *ctx, bool bit); /* a write slot */
    void *ctx;
} ow_bus_t;

/* Maxim CRC-8 over n bytes, starting from 0. A buffer whose last byte is its CRC gives 0. */
uint8_t ow_crc8(const uint8_t *buf, size_t n);

/* A ROM code as read (family first, CRC last): its CRC is right and its family is not 0. */
bool ow_rom_valid(const uint8_t rom[OW_ROM_BYTES]);

/* A family code's part name, or NULL when the table does not know it. */
const char *ow_family_name(uint8_t family);

/* True for the six commands above. */
bool ow_command_allowed(uint8_t cmd);

/* Send a command byte, least significant bit first. STARK_ERR_NOT_SUPPORTED, and nothing on the
 * wire, for any byte ow_command_allowed() refuses. */
stark_err_t ow_command(const ow_bus_t *bus, uint8_t cmd);

/* Address one device: 0x55, then its eight ROM bytes. */
stark_err_t ow_match_rom(const ow_bus_t *bus, const uint8_t rom[OW_ROM_BYTES]);

/* Read n bytes, least significant bit first. */
void ow_read_bytes(const ow_bus_t *bus, uint8_t *out, size_t n);

/*
 * Read ROM (0x33): the single device on the bus. STARK_ERR_NOT_FOUND without a presence pulse;
 * STARK_ERR_IO when the code's CRC fails or the family is 0 (two devices answering at once, or
 * a line held low).
 */
stark_err_t ow_read_rom(const ow_bus_t *bus, uint8_t rom[OW_ROM_BYTES]);

/* The state of a Search ROM enumeration (application note 187). Zero it to start. */
typedef struct {
    uint8_t rom[OW_ROM_BYTES];
    uint8_t last_discrepancy; /* 0: none left below which to branch */
    bool done;                /* the last device was found */
} ow_search_t;

/*
 * Find the next device. STARK_OK: s->rom holds it (CRC checked). STARK_ERR_NOT_FOUND: no more
 * devices, or no presence pulse. STARK_ERR_IO: the bus answered nonsense (both bits 1 mid-
 * search, or a code that fails its CRC or has family 0, as a line held low gives); the search
 * is over. Devices come in ascending order of their ROM bits, least significant first.
 */
stark_err_t ow_search_next(ow_search_t *s, const ow_bus_t *bus);

/* A DS18B20 scratchpad (nine bytes as read). */
typedef struct {
    int32_t c16;         /* the temperature in sixteenths of a degree Celsius */
    uint8_t resolution;  /* 9 to 12 bits, from the configuration register */
    bool power_on_value; /* 85.000 C exactly: the reset value, not necessarily a reading */
} ds18b20_t;

/* STARK_ERR_IO when the CRC fails (all 0xFF from an absent device fails it) or the configuration
 * register's fixed bits are wrong (all 0x00 from a line held low). */
stark_err_t ds18b20_scratchpad(const uint8_t sp[9], ds18b20_t *out);
