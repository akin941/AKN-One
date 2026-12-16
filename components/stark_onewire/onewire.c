/*
 * onewire.c — CRC-8, ROM codes, the read-only command table, Read ROM and Search ROM
 * (TASKS.md STARK-1103). Pure; see onewire.h.
 */
#include "onewire.h"

#include <string.h>

uint8_t ow_crc8(const uint8_t *buf, size_t n)
{
    uint8_t crc = 0u;
    for (size_t i = 0u; i < n; i++) {
        uint8_t b = buf[i];
        for (unsigned k = 0u; k < 8u; k++) {
            uint8_t mix = (uint8_t)((crc ^ b) & 1u);
            crc = (uint8_t)(crc >> 1);
            if (mix != 0u) {
                crc ^= 0x8Cu; /* x^8 + x^5 + x^4 + 1, reflected */
            }
            b = (uint8_t)(b >> 1);
        }
    }
    return crc;
}

bool ow_rom_valid(const uint8_t rom[OW_ROM_BYTES])
{
    return rom[0] != 0u && ow_crc8(rom, OW_ROM_BYTES) == 0u;
}

const char *ow_family_name(uint8_t family)
{
    switch (family) {
        case OW_FAMILY_DS1990A:
            return "DS1990A";
        case OW_FAMILY_DS18S20:
            return "DS18S20";
        case OW_FAMILY_DS1822:
            return "DS1822";
        case OW_FAMILY_DS18B20:
            return "DS18B20";
        case OW_FAMILY_DS2431:
            return "DS2431";
        default:
            return NULL;
    }
}

bool ow_command_allowed(uint8_t cmd)
{
    switch (cmd) {
        case OW_CMD_READ_ROM:
        case OW_CMD_SEARCH_ROM:
        case OW_CMD_MATCH_ROM:
        case OW_CMD_SKIP_ROM:
        case OW_CMD_CONVERT_T:
        case OW_CMD_READ_SCRATCHPAD:
            return true;
        default:
            return false;
    }
}

/* The one byte writer; static, so only the two senders below can reach it. */
static void write_byte(const ow_bus_t *bus, uint8_t v)
{
    for (unsigned k = 0u; k < 8u; k++) {
        bus->write_bit(bus->ctx, ((v >> k) & 1u) != 0u);
    }
}

stark_err_t ow_command(const ow_bus_t *bus, uint8_t cmd)
{
    if (bus == NULL || !ow_command_allowed(cmd)) {
        return (bus == NULL) ? STARK_ERR_INVALID_ARG : STARK_ERR_NOT_SUPPORTED;
    }
    write_byte(bus, cmd);
    return STARK_OK;
}

stark_err_t ow_match_rom(const ow_bus_t *bus, const uint8_t rom[OW_ROM_BYTES])
{
    if (bus == NULL || rom == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    write_byte(bus, OW_CMD_MATCH_ROM);
    for (unsigned i = 0u; i < OW_ROM_BYTES; i++) {
        write_byte(bus, rom[i]);
    }
    return STARK_OK;
}

void ow_read_bytes(const ow_bus_t *bus, uint8_t *out, size_t n)
{
    for (size_t i = 0u; i < n; i++) {
        uint8_t v = 0u;
        for (unsigned k = 0u; k < 8u; k++) {
            if (bus->read_bit(bus->ctx)) {
                v = (uint8_t)(v | (1u << k));
            }
        }
        out[i] = v;
    }
}

stark_err_t ow_read_rom(const ow_bus_t *bus, uint8_t rom[OW_ROM_BYTES])
{
    if (bus == NULL || rom == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    if (!bus->reset(bus->ctx)) {
        return STARK_ERR_NOT_FOUND;
    }
    (void)ow_command(bus, OW_CMD_READ_ROM);
    ow_read_bytes(bus, rom, OW_ROM_BYTES);
    return ow_rom_valid(rom) ? STARK_OK : STARK_ERR_IO;
}

stark_err_t ow_search_next(ow_search_t *s, const ow_bus_t *bus)
{
    if (s == NULL || bus == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    if (s->done) {
        return STARK_ERR_NOT_FOUND;
    }
    if (!bus->reset(bus->ctx)) {
        memset(s, 0, sizeof *s);
        return STARK_ERR_NOT_FOUND;
    }
    (void)ow_command(bus, OW_CMD_SEARCH_ROM);
    uint8_t last_zero = 0u;
    for (unsigned bit = 1u; bit <= 64u; bit++) {
        unsigned byte = (bit - 1u) / 8u;
        uint8_t mask = (uint8_t)(1u << ((bit - 1u) % 8u));
        bool id = bus->read_bit(bus->ctx);
        bool cmp = bus->read_bit(bus->ctx);
        bool dir;
        if (id && cmp) {
            s->done = true; /* nobody answered this bit */
            return STARK_ERR_IO;
        }
        if (id != cmp) {
            dir = id;
        } else if (bit < s->last_discrepancy) {
            dir = (s->rom[byte] & mask) != 0u;
        } else {
            dir = (bit == s->last_discrepancy);
        }
        if (id == cmp && !dir) {
            last_zero = (uint8_t)bit;
        }
        if (dir) {
            s->rom[byte] = (uint8_t)(s->rom[byte] | mask);
        } else {
            s->rom[byte] = (uint8_t)(s->rom[byte] & (uint8_t)~mask);
        }
        bus->write_bit(bus->ctx, dir);
    }
    s->last_discrepancy = last_zero;
    if (last_zero == 0u) {
        s->done = true;
    }
    if (!ow_rom_valid(s->rom)) {
        s->done = true;
        return STARK_ERR_IO;
    }
    return STARK_OK;
}

stark_err_t ds18b20_scratchpad(const uint8_t sp[9], ds18b20_t *out)
{
    if (sp == NULL || out == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    /* The configuration register's bit 7 reads 0 and bits 4..0 read 1 (datasheet): an all-zero
     * scratchpad from a line held low passes the CRC but not this. */
    if (ow_crc8(sp, 9u) != 0u || (sp[4] & 0x9Fu) != 0x1Fu) {
        return STARK_ERR_IO;
    }
    out->resolution = (uint8_t)(9u + ((sp[4] >> 5) & 3u));
    /* The bits below the resolution are undefined (datasheet): masked away. */
    uint16_t raw = (uint16_t)(((unsigned)sp[1] << 8) | sp[0]);
    raw = (uint16_t)(raw & (uint16_t) ~((1u << (12u - out->resolution)) - 1u));
    /* Sixteenths of a degree, two's complement. */
    out->c16 = ((raw & 0x8000u) != 0u) ? (int32_t)raw - 65536 : (int32_t)raw;
    out->power_on_value = raw == 0x0550u;
    return STARK_OK;
}
