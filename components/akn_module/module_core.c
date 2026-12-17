/*
 * module_core.c — discovery and capability state (module_core.h). Pure.
 */
#include "module_core.h"
#include <stdio.h>
#include <string.h>

/* An exclusive capability can have only one provider: the PN532 has one fixed
 * address, and slot 0 is the only slot that wires a radio's or the LF module's lines. */
#define CAPS_EXCLUSIVE (AKN_CAP_NFC | AKN_CAP_SUBGHZ | AKN_CAP_LF125 | AKN_CAP_ONEWIRE)
/* These say how a slot is wired; they enable a claim, never an app. */
#define CAPS_WIRING    (AKN_CAP_MOD_SPI | AKN_CAP_MOD_IRQ)

static void lock(module_core_t *c)
{
    if (c->io.lock != NULL) {
        c->io.lock(c->io.ctx);
    }
}

static void unlock(module_core_t *c)
{
    if (c->io.unlock != NULL) {
        c->io.unlock(c->io.ctx);
    }
}

/* FNV-1a: tells two reads apart without keeping a second copy of them. */
static uint32_t hash32(const uint8_t *b, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) {
        h = (h ^ b[i]) * 16777619u;
    }
    return h;
}

static void clear_entry(module_slot_t *s)
{
    uint8_t index = s->e.slot;
    memset(&s->e, 0, sizeof s->e);
    s->e.kind = AKN_MODULE_SLOT;
    s->e.state = AKN_MODULE_ABSENT;
    s->e.slot = index;
    s->valid = false;
}

static void make_generic(module_slot_t *s, module_desc_result_t why)
{
    clear_entry(s);
    s->e.state = AKN_MODULE_GENERIC;
    s->e.why = why;
}

static void accept(module_slot_t *s, const uint8_t *raw)
{
    module_desc_t d;
    module_desc_result_t r = module_desc_parse(raw, MODULE_DESC_SIZE, &d);
    if (r != MODULE_DESC_OK) {
        make_generic(s, r);
        return;
    }
    clear_entry(s);
    s->e.id = d.id;
    s->e.rev = d.rev;
    s->e.declared = d.caps;
    memcpy(s->e.name, d.name, sizeof s->e.name);
    if (module_desc_caps_supported(d.caps)) {
        s->e.state = AKN_MODULE_KNOWN;
        s->valid = true;
    } else {
        s->e.state = AKN_MODULE_GENERIC;
        s->e.unsupported = true;
    }
}

/* Every lease on this slot goes stale. */
static void revoke(module_slot_t *s)
{
    s->gen++;
    s->owner = NULL;
    s->claimed = 0;
}

/* Marks conflicting slots and returns the capabilities they withhold. */
static uint32_t resolve_conflicts(module_core_t *c)
{
    uint32_t withheld = 0;
    for (size_t i = 0; i < c->n; i++) {
        if (c->slot[i].valid) {
            c->slot[i].e.state = AKN_MODULE_KNOWN;
        }
    }
    for (size_t i = 0; i < c->n; i++) {
        module_slot_t *a = &c->slot[i];
        for (size_t j = i + 1; a->valid && j < c->n; j++) {
            module_slot_t *b = &c->slot[j];
            if (!b->valid) {
                continue;
            }
            uint32_t ex = (a->e.declared | b->e.declared) & CAPS_EXCLUSIVE;
            uint32_t both = a->e.declared & b->e.declared & CAPS_EXCLUSIVE;
            if (both != 0 || (a->e.id == b->e.id && ex != 0)) {
                a->e.state = AKN_MODULE_CONFLICT;
                b->e.state = AKN_MODULE_CONFLICT;
                withheld |= ex;
                revoke(a);
                revoke(b);
            }
        }
    }
    return withheld;
}

/* With the lock held. */
static bool recompute(module_core_t *c)
{
    uint32_t withheld = resolve_conflicts(c);
    uint32_t caps = c->confirmed & ~withheld & AKN_CAPS_KNOWN & ~(uint32_t)CAPS_WIRING;
    bool changed = caps != c->caps;
    c->caps = caps;
    return changed;
}

void module_core_init(module_core_t *c, const module_io_t *io, const module_wiring_t *wires,
                      size_t n)
{
    memset(c, 0, sizeof *c);
    c->io = *io;
    c->n = n < AKN_MODULE_SLOTS ? n : AKN_MODULE_SLOTS;
    for (size_t i = 0; i < c->n; i++) {
        c->slot[i].wire = wires[i];
        c->slot[i].e.slot = (uint8_t)i;
        clear_entry(&c->slot[i]);
    }
}

/* One slot's work after its bus calls; true if the entry changed. */
static bool apply(module_slot_t *s, akn_err_t probe, akn_err_t read, const uint8_t *raw)
{
    if (probe != AKN_OK) {
        s->seen = false;
        s->read_errors = 0;
        if (s->misses < MODULE_MISS_LIMIT) {
            s->misses++;
        }
        if (s->misses < MODULE_MISS_LIMIT || s->e.state == AKN_MODULE_ABSENT) {
            return false;
        }
        s->accepted = false;
        clear_entry(s);
        return true;
    }
    s->misses = 0;
    if (read != AKN_OK) {
        s->seen = false;
        if (s->read_errors < MODULE_READ_LIMIT) {
            s->read_errors++;
        }
        if (s->e.state != AKN_MODULE_ABSENT || s->read_errors < MODULE_READ_LIMIT) {
            return false; /* a known entry survives; a new slot gets a few tries */
        }
        make_generic(s, MODULE_DESC_TRUNCATED);
        return true;
    }
    s->read_errors = 0;
    uint32_t h = hash32(raw, MODULE_DESC_SIZE);
    bool stable = s->seen && h == s->seen_hash;
    s->seen = true;
    s->seen_hash = h;
    if (!stable || (s->accepted && h == s->accepted_hash)) {
        return false;
    }
    s->accepted = true;
    s->accepted_hash = h;
    accept(s, raw);
    return true;
}

uint32_t module_core_tick(module_core_t *c)
{
    uint32_t changed = 0;
    for (size_t i = 0; i < c->n; i++) {
        module_slot_t *s = &c->slot[i];
        uint8_t raw[MODULE_DESC_SIZE];
        akn_err_t read = AKN_ERR_STATE;
        /* addr 0 means the board wires no ID EEPROM for this slot (the kit): no bus
         * traffic at all, the slot simply stays ABSENT. */
        akn_err_t probe = s->wire.addr != 0u
                              ? c->io.probe(c->io.ctx, s->wire.addr)
                              : AKN_ERR_NOT_FOUND;
        if (probe == AKN_OK) {
            read = c->io.read(c->io.ctx, s->wire.addr, 0, raw, sizeof raw);
        }
        lock(c);
        if (apply(s, probe, read, raw)) {
            revoke(s); /* removed or replaced: the old module's lease dies with it */
            changed |= UINT32_C(1) << i;
        }
        unlock(c);
    }
    if (changed != 0) {
        lock(c);
        (void)recompute(c);
        unlock(c);
    }
    return changed;
}

bool module_core_confirm(module_core_t *c, uint32_t caps, bool present)
{
    lock(c);
    if (present) {
        c->confirmed |= caps;
    } else {
        c->confirmed &= ~caps;
    }
    bool changed = recompute(c);
    unlock(c);
    return changed;
}

uint32_t module_core_caps(module_core_t *c)
{
    lock(c);
    uint32_t caps = c->caps;
    unlock(c);
    return caps;
}

void module_core_provide(module_core_t *c, akn_module_kind_t kind, const char *name,
                         uint32_t caps)
{
    lock(c);
    size_t max = sizeof c->provider / sizeof c->provider[0];
    if (c->n_providers < max) {
        c->provider[c->n_providers].kind = kind;
        c->provider[c->n_providers].name = name;
        c->provider[c->n_providers].caps = caps;
        c->n_providers++;
    }
    unlock(c);
}

size_t module_core_list(module_core_t *c, akn_module_entry_t *out, size_t max)
{
    lock(c);
    size_t count = 0;
    for (size_t i = 0; out != NULL && i < c->n && count < max; i++) {
        out[count] = c->slot[i].e;
        out[count].confirmed = c->slot[i].e.declared & c->confirmed;
        count++;
    }
    for (size_t i = 0; out != NULL && i < c->n_providers && count < max; i++) {
        akn_module_entry_t *e = &out[count++];
        memset(e, 0, sizeof *e);
        e->kind = c->provider[i].kind;
        e->declared = c->provider[i].caps;
        e->confirmed = c->provider[i].caps & c->confirmed;
        e->state = e->confirmed != 0 ? AKN_MODULE_KNOWN : AKN_MODULE_ABSENT;
        (void)snprintf(e->name, sizeof e->name, "%s", c->provider[i].name);
    }
    size_t total = c->n + c->n_providers;
    unlock(c);
    return total;
}

static module_slot_t *leased(module_core_t *c, const akn_module_lease_t *l)
{
    if (l == NULL || l->slot >= c->n) {
        return NULL;
    }
    module_slot_t *s = &c->slot[l->slot];
    return s->owner != NULL && s->gen == l->gen ? s : NULL;
}

akn_err_t module_core_claim(module_core_t *c, uint8_t slot, uint32_t caps, const char *owner,
                              akn_module_lease_t *out)
{
    if (slot >= c->n || owner == NULL || out == NULL || caps == 0 ||
        (caps & ~(uint32_t)CAPS_WIRING) != 0) {
        return AKN_ERR_INVALID_ARG;
    }
    akn_err_t err = AKN_OK;
    lock(c);
    module_slot_t *s = &c->slot[slot];
    bool wired = ((caps & AKN_CAP_MOD_SPI) == 0 || s->wire.cs >= 0) &&
                 ((caps & AKN_CAP_MOD_IRQ) == 0 || (s->wire.irq0 >= 0 && s->wire.irq1 >= 0));
    if (s->e.state != AKN_MODULE_KNOWN) {
        err = AKN_ERR_NOT_FOUND;
    } else if ((s->e.declared & caps) != caps || !wired) {
        err = AKN_ERR_NOT_SUPPORTED;
    } else if (s->owner != NULL) {
        err = AKN_ERR_BUSY;
    } else {
        s->owner = owner;
        s->claimed = caps;
        out->slot = slot;
        out->gen = s->gen;
    }
    unlock(c);
    return err;
}

void module_core_release(module_core_t *c, const akn_module_lease_t *l)
{
    lock(c);
    module_slot_t *s = leased(c, l);
    if (s != NULL) {
        revoke(s);
    }
    unlock(c);
}

bool module_core_lease_valid(module_core_t *c, const akn_module_lease_t *l)
{
    lock(c);
    bool valid = leased(c, l) != NULL;
    unlock(c);
    return valid;
}

akn_err_t module_core_lease_pins(module_core_t *c, const akn_module_lease_t *l, int *cs,
                                   int *irq0, int *irq1)
{
    if (cs == NULL || irq0 == NULL || irq1 == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    lock(c);
    module_slot_t *s = leased(c, l);
    akn_err_t err = s != NULL ? AKN_OK : AKN_ERR_STATE;
    if (s != NULL) {
        *cs = (s->claimed & AKN_CAP_MOD_SPI) != 0 ? s->wire.cs : -1;
        *irq0 = (s->claimed & AKN_CAP_MOD_IRQ) != 0 ? s->wire.irq0 : -1;
        *irq1 = (s->claimed & AKN_CAP_MOD_IRQ) != 0 ? s->wire.irq1 : -1;
    }
    unlock(c);
    return err;
}
