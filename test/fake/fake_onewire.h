/*
 * fake_onewire.h — a modelled 1-Wire bus of up to eight devices (TASKS.md STARK-1103, test-only).
 * The model answers resets, Read ROM, Search ROM (the wired-AND of every still-selected
 * device's bit and its complement), Match ROM, Skip ROM, Convert T and Read Scratchpad, and
 * records every command byte that reached it, so a test can show nothing else was written.
 * STARK-1104's fake LF transport drives the same model behind the transport seam.
 */
#pragma once

#include <stdbool.h>
#include <stdint.h>

#define FAKE_OW_MAX 8u
#define FAKE_OW_LOG 64u

typedef struct {
    uint8_t rom[8];
    uint8_t scratch[9]; /* what Read Scratchpad returns (a DS18B20's nine bytes) */
} fake_ow_dev_t;

typedef struct {
    fake_ow_dev_t dev[FAKE_OW_MAX];
    unsigned n;
    bool stuck_low; /* the line held low: presence always, every read slot 0 */
    /* state */
    unsigned st;
    bool active[FAKE_OW_MAX];
    uint8_t byte;
    unsigned nbits;
    unsigned pos;   /* search bit, match bit or output bit */
    unsigned phase; /* search: 0 id bit, 1 complement, 2 the direction write */
    /* what happened */
    uint8_t log[FAKE_OW_LOG]; /* command bytes, in order */
    unsigned nlog;
    unsigned resets;
    unsigned converts;
} fake_ow_t;

void fake_ow_init(fake_ow_t *b);
bool fake_ow_reset(void *ctx);
bool fake_ow_read_bit(void *ctx);
void fake_ow_write_bit(void *ctx, bool bit);
