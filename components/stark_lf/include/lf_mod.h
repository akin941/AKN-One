/*
 * lf_mod.h — who holds the LF lab module (TASKS.md STARK-1104, ADR-0035 §2). Pure: the module
 * table, the claim, the transport and the capability word are callbacks, so the decision is
 * host-tested; stark_lf.c binds them to stark_module and stark_lf_transport.
 *
 * On every module change: a held lease that went stale is let go (transport closed, both bits
 * withdrawn); with nothing held, the first KNOWN, supported slot entry that declares LF125 is
 * claimed (MOD_SPI | MOD_IRQ), its transport opened, and the bits confirmed: LF125 on a good
 * open, ONEWIRE when the 1-Wire line also idles high.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "stark_err.h"
#include "stark_module.h"

typedef enum {
    LF_MOD_LOG_READY, /* a = slot, b = 1 when 1-Wire idles high */
    LF_MOD_LOG_LOST,  /* a = slot */
    LF_MOD_LOG_FAIL,  /* a = slot, b = the stark_err_t of the claim or the open */
} lf_mod_log_t;

typedef struct {
    size_t (*list)(void *ctx, stark_module_entry_t *out, size_t max);
    stark_err_t (*claim)(void *ctx, uint8_t slot, stark_module_lease_t *out);
    void (*release)(void *ctx, const stark_module_lease_t *lease);
    bool (*lease_valid)(void *ctx, const stark_module_lease_t *lease);
    stark_err_t (*open)(void *ctx, const stark_module_lease_t *lease);
    void (*close)(void *ctx);
    bool (*line_idle_high)(void *ctx);
    void (*confirm)(void *ctx, uint32_t caps, bool present);
    void (*log)(void *ctx, lf_mod_log_t what, unsigned a, unsigned b);
    void *ctx;
} lf_mod_io_t;

typedef struct {
    lf_mod_io_t io;
    bool held;
    stark_module_lease_t lease;
    uint8_t failed_slot; /* a slot whose claim or open failed: not retried until it changes */
    bool failed;
} lf_mod_t;

void lf_mod_init(lf_mod_t *m, const lf_mod_io_t *io);

/* Re-decide after a module change. Returns true when the held state changed. */
bool lf_mod_refresh(lf_mod_t *m);

/* True while the module is held (the transport is open on a valid lease). */
bool lf_mod_held(const lf_mod_t *m);
