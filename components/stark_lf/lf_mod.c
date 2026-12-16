/*
 * lf_mod.c — the LF lab module's owner decision (TASKS.md STARK-1104). Pure; see lf_mod.h.
 */
#include "lf_mod.h"

#include <string.h>

#define LF_BITS (STARK_CAP_LF125 | STARK_CAP_ONEWIRE)

void lf_mod_init(lf_mod_t *m, const lf_mod_io_t *io)
{
    memset(m, 0, sizeof *m);
    m->io = *io;
}

bool lf_mod_held(const lf_mod_t *m)
{
    return m->held;
}

static void let_go(lf_mod_t *m)
{
    m->io.close(m->io.ctx);
    m->io.release(m->io.ctx, &m->lease);
    m->io.confirm(m->io.ctx, LF_BITS, false);
    m->io.log(m->io.ctx, LF_MOD_LOG_LOST, m->lease.slot, 0u);
    m->held = false;
}

bool lf_mod_refresh(lf_mod_t *m)
{
    if (m->held) {
        if (m->io.lease_valid(m->io.ctx, &m->lease)) {
            return false;
        }
        let_go(m);
        m->failed = false;
        return true;
    }
    stark_module_entry_t e[STARK_MODULE_ENTRIES];
    size_t n = m->io.list(m->io.ctx, e, STARK_MODULE_ENTRIES);
    if (n > STARK_MODULE_ENTRIES) {
        n = STARK_MODULE_ENTRIES;
    }
    bool any = false;
    for (size_t i = 0; i < n; i++) {
        if (e[i].kind != STARK_MODULE_SLOT || e[i].state != STARK_MODULE_KNOWN ||
            e[i].unsupported || (e[i].declared & STARK_CAP_LF125) == 0u) {
            continue;
        }
        any = true;
        if (m->failed && m->failed_slot == e[i].slot) {
            continue;
        }
        stark_module_lease_t lease;
        stark_err_t err = m->io.claim(m->io.ctx, e[i].slot, &lease);
        if (err == STARK_OK) {
            err = m->io.open(m->io.ctx, &lease);
            if (err != STARK_OK) {
                m->io.release(m->io.ctx, &lease);
            }
        }
        if (err != STARK_OK) {
            m->failed = true;
            m->failed_slot = e[i].slot;
            m->io.log(m->io.ctx, LF_MOD_LOG_FAIL, e[i].slot, (unsigned)err);
            continue;
        }
        m->held = true;
        m->lease = lease;
        bool ow = m->io.line_idle_high(m->io.ctx);
        m->io.confirm(m->io.ctx, STARK_CAP_LF125, true);
        m->io.confirm(m->io.ctx, STARK_CAP_ONEWIRE, ow);
        m->io.log(m->io.ctx, LF_MOD_LOG_READY, e[i].slot, ow ? 1u : 0u);
        return true;
    }
    if (!any) {
        m->failed = false; /* the module left: the next one gets a fresh try */
    }
    return false;
}
