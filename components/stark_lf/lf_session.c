/*
 * lf_session.c — a 125 kHz read and a 1-Wire scan (TASKS.md STARK-1105). Pure; see lf_session.h.
 */
#include "lf_session.h"

#include <string.h>

#define TAKE_MS 50u

static bool try_decode(const lf_sym_t *buf, size_t n, lf_tag_t *out)
{
    em4100_tag_t em;
    if (em4100_decode(buf, n, &em) == STARK_OK && em.frames >= LF_SESSION_FRAMES) {
        out->kind = LF_TAG_EM4100;
        out->em = em;
        return true;
    }
    hid_tag_t hid;
    if (hid_decode(buf, n, &hid) == STARK_OK && hid.frames >= LF_SESSION_FRAMES) {
        out->kind = LF_TAG_HID;
        out->hid = hid;
        return true;
    }
    return false;
}

stark_err_t lf_session_read(const lf_reader_io_t *io, lf_sym_t *buf, size_t cap,
                            uint32_t timeout_ms, lf_tag_t *out)
{
    if (io == NULL || buf == NULL || out == NULL || cap < 2u * LF_SESSION_TRY_EDGES) {
        return STARK_ERR_INVALID_ARG;
    }
    memset(out, 0, sizeof *out);
    if (timeout_ms > LF_SESSION_MAX_MS) {
        timeout_ms = LF_SESSION_MAX_MS;
    }
    stark_err_t err = io->start(io->ctx);
    if (err != STARK_OK) {
        return err;
    }
    uint32_t t0 = io->now_ms(io->ctx);
    size_t n = 0;
    size_t since = 0;
    bool found = false;
    for (;;) {
        uint32_t elapsed = io->now_ms(io->ctx) - t0;
        if (elapsed >= timeout_ms) {
            break;
        }
        if (n == cap) {
            /* Full: keep the newer half, so a tag that arrives late still has room. */
            memmove(buf, buf + cap / 2u, (cap - cap / 2u) * sizeof buf[0]);
            n = cap - cap / 2u;
        }
        size_t got = io->take(io->ctx, buf + n, cap - n, TAKE_MS);
        n += got;
        since += got;
        out->edges += (uint32_t)got;
        if (since >= LF_SESSION_TRY_EDGES) {
            since = 0;
            if (try_decode(buf, n, out)) {
                found = true;
                break;
            }
        }
    }
    if (!found && since > 0u) {
        found = try_decode(buf, n, out);
    }
    io->stop(io->ctx);
    out->elapsed_ms = io->now_ms(io->ctx) - t0;
    return found ? STARK_OK : STARK_ERR_NOT_FOUND;
}

bool lf_ow_is_thermometer(uint8_t family)
{
    return family == OW_FAMILY_DS18B20 || family == OW_FAMILY_DS1822;
}

static stark_err_t read_temp(const ow_bus_t *bus, void (*delay_ms)(void *ctx, uint32_t ms),
                             void *ctx, lf_ow_dev_t *d)
{
    if (!bus->reset(bus->ctx)) {
        return STARK_ERR_NOT_FOUND;
    }
    (void)ow_match_rom(bus, d->rom);
    (void)ow_command(bus, OW_CMD_CONVERT_T);
    delay_ms(ctx, LF_OW_CONVERT_MS);
    if (!bus->reset(bus->ctx)) {
        return STARK_ERR_NOT_FOUND;
    }
    (void)ow_match_rom(bus, d->rom);
    (void)ow_command(bus, OW_CMD_READ_SCRATCHPAD);
    uint8_t sp[9];
    ow_read_bytes(bus, sp, sizeof sp);
    return ds18b20_scratchpad(sp, &d->temp);
}

stark_err_t lf_ow_scan(const ow_bus_t *bus, void (*delay_ms)(void *ctx, uint32_t ms), void *ctx,
                       lf_ow_dev_t *out, size_t max, size_t *n)
{
    if (bus == NULL || delay_ms == NULL || out == NULL || n == NULL) {
        return STARK_ERR_INVALID_ARG;
    }
    *n = 0;
    ow_search_t s;
    memset(&s, 0, sizeof s);
    stark_err_t err = STARK_OK;
    while (*n < max) {
        err = ow_search_next(&s, bus);
        if (err != STARK_OK) {
            break;
        }
        memset(&out[*n], 0, sizeof out[*n]);
        memcpy(out[*n].rom, s.rom, OW_ROM_BYTES);
        (*n)++;
    }
    if (err == STARK_ERR_NOT_FOUND) {
        err = STARK_OK; /* the end of the search, or an empty bus */
    }
    for (size_t i = 0; i < *n; i++) {
        if (!lf_ow_is_thermometer(out[i].rom[0])) {
            continue;
        }
        if (read_temp(bus, delay_ms, ctx, &out[i]) == STARK_OK) {
            out[i].has_temp = true;
        } else {
            out[i].temp_failed = true;
        }
    }
    return err;
}
