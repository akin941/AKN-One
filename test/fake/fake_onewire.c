/*
 * fake_onewire.c — the modelled 1-Wire bus (test-only); see fake_onewire.h.
 */
#include "fake_onewire.h"

#include <string.h>

enum { ST_IDLE, ST_ROM_CMD, ST_SEARCH, ST_MATCH, ST_FUNC, ST_OUT_ROM, ST_OUT_SP };

static bool rom_bit(const fake_ow_dev_t *d, unsigned i)
{
    return ((d->rom[i / 8u] >> (i % 8u)) & 1u) != 0u;
}

static bool sp_bit(const fake_ow_dev_t *d, unsigned i)
{
    return ((d->scratch[i / 8u] >> (i % 8u)) & 1u) != 0u;
}

/* The wired-AND: the line is low if any selected device pulls it low. */
static bool wired_and(const fake_ow_t *b, bool (*bit)(const fake_ow_dev_t *, unsigned), unsigned i,
                      bool complement)
{
    bool line = true;
    for (unsigned k = 0u; k < b->n; k++) {
        if (b->active[k]) {
            bool v = bit(&b->dev[k], i);
            line = line && (complement ? !v : v);
        }
    }
    return line;
}

void fake_ow_init(fake_ow_t *b)
{
    memset(b, 0, sizeof *b);
}

bool fake_ow_reset(void *ctx)
{
    fake_ow_t *b = ctx;
    b->resets++;
    b->st = ST_ROM_CMD;
    b->nbits = 0u;
    b->byte = 0u;
    for (unsigned k = 0u; k < FAKE_OW_MAX; k++) {
        b->active[k] = k < b->n;
    }
    return b->stuck_low || b->n > 0u;
}

static void command(fake_ow_t *b, uint8_t cmd)
{
    if (b->nlog < FAKE_OW_LOG) {
        b->log[b->nlog++] = cmd;
    }
    b->pos = 0u;
    b->phase = 0u;
    if (b->st == ST_ROM_CMD) {
        b->st = (cmd == 0x33u)   ? ST_OUT_ROM
                : (cmd == 0xF0u) ? ST_SEARCH
                : (cmd == 0x55u) ? ST_MATCH
                : (cmd == 0xCCu) ? ST_FUNC
                                 : ST_IDLE;
    } else {
        if (cmd == 0x44u) {
            b->converts++;
        }
        b->st = (cmd == 0xBEu) ? ST_OUT_SP : ST_IDLE;
    }
}

void fake_ow_write_bit(void *ctx, bool bit)
{
    fake_ow_t *b = ctx;
    if (b->stuck_low) {
        return;
    }
    switch (b->st) {
        case ST_ROM_CMD:
        case ST_FUNC:
            b->byte = (uint8_t)(b->byte | ((bit ? 1u : 0u) << b->nbits));
            if (++b->nbits == 8u) {
                uint8_t cmd = b->byte;
                b->byte = 0u;
                b->nbits = 0u;
                command(b, cmd);
            }
            break;
        case ST_SEARCH:
        case ST_MATCH:
            if (b->st == ST_SEARCH && b->phase != 2u) {
                b->st = ST_IDLE; /* a write where a read was due: the devices drop out */
                break;
            }
            for (unsigned k = 0u; k < b->n; k++) {
                if (b->active[k] && rom_bit(&b->dev[k], b->pos) != bit) {
                    b->active[k] = false;
                }
            }
            b->phase = 0u;
            if (++b->pos == 64u) {
                b->st = ST_FUNC;
                b->nbits = 0u;
                b->byte = 0u;
            }
            break;
        default:
            break;
    }
}

bool fake_ow_read_bit(void *ctx)
{
    fake_ow_t *b = ctx;
    if (b->stuck_low) {
        return false;
    }
    switch (b->st) {
        case ST_SEARCH:
            if (b->phase == 0u) {
                b->phase = 1u;
                return wired_and(b, rom_bit, b->pos, false);
            }
            if (b->phase == 1u) {
                b->phase = 2u;
                return wired_and(b, rom_bit, b->pos, true);
            }
            return true;
        case ST_OUT_ROM:
            return (b->pos < 64u) ? wired_and(b, rom_bit, b->pos++, false) : true;
        case ST_OUT_SP:
            return (b->pos < 72u) ? wired_and(b, sp_bit, b->pos++, false) : true;
        default:
            return true; /* the pull-up; a finished conversion reads 1 */
    }
}
