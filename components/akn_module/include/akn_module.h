/*
 * akn_module.h — L3 module bus (TASKS.md AKN-0502, ADR-0021): follows the
 * ID EEPROM in each slot and publishes capabilities. A descriptor only
 * declares; a capability counts once a driver confirms it. Changes are
 * published as AKN_EVT_SYSTEM / AKN_SYS_MODULE.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "module_desc.h"
#include "akn_caps.h"
#include "akn_err.h"

#define AKN_SYS_MODULE     6u
#define AKN_MODULE_SLOTS   2u                        /* HARDWARE.md §6 */
#define AKN_MODULE_ENTRIES (AKN_MODULE_SLOTS + 2u) /* the slots, then two providers */

typedef enum {
    AKN_MODULE_ONBOARD, /* soldered to the board: IR */
    AKN_MODULE_BUS,     /* answers on the bus itself, no EEPROM: the PN532 */
    AKN_MODULE_SLOT     /* identified by an ID EEPROM */
} akn_module_kind_t;

typedef enum {
    AKN_MODULE_ABSENT,  /* a slot: "no ID" — the connector has no presence pin (ADR-0021 §4) */
    AKN_MODULE_KNOWN,   /* a valid descriptor, or a confirmed provider */
    AKN_MODULE_GENERIC, /* answered, content unusable: no capabilities */
    AKN_MODULE_CONFLICT /* overlaps another slot: its capabilities are withheld */
} akn_module_state_t;

typedef struct {
    akn_module_kind_t kind;
    akn_module_state_t state;
    uint8_t slot; /* AKN_MODULE_SLOT */
    uint16_t id;
    uint8_t rev;
    uint32_t declared;        /* descriptor bits, unknown ones included */
    uint32_t confirmed;       /* the subset a driver has confirmed */
    module_desc_result_t why; /* GENERIC: why the content was rejected */
    bool unsupported;         /* GENERIC: a valid descriptor, an impossible combination */
    char name[MODULE_NAME_MAX + 1];
} akn_module_entry_t;

/*
 * Reads every slot twice so the first table is settled, logs a line per slot
 * and starts the polling task. Never fails the boot: AKN_OK without an I2C
 * bus too (`module: not fitted`, every slot absent).
 */
akn_err_t akn_module_init(void);

/* Copies up to max entries; returns how many exist. Any task. */
size_t akn_module_list(akn_module_entry_t *out, size_t max);

/* The effective capabilities: confirmed, not withheld, known. Any task. */
uint32_t akn_module_caps(void);

/* A driver's word on capability bits, through the composition root. */
void akn_module_confirm(uint32_t caps, bool present);

/*
 * Lists a provider with no EEPROM of its own: onboard IR, the PN532 on the bus
 * (ADR-0021 §3). `name` must outlive the firmware. It reads as present while a
 * driver confirms `caps`. Up to two; extras are ignored.
 */
void akn_module_provide(akn_module_kind_t kind, const char *name, uint32_t caps);

/* ---- CS / IRQ arbitration (AKN-0503) ----------------------------------- */

/* A driver's hold on a slot's lines. Removal or replacement of the module
 * invalidates it at once; the owner hears through AKN_SYS_MODULE. */
typedef struct {
    uint8_t slot;
    uint32_t gen;
} akn_module_lease_t;

/*
 * Claims a slot's lines for owner: caps is AKN_CAP_MOD_SPI and/or
 * AKN_CAP_MOD_IRQ. AKN_ERR_INVALID_ARG for anything else,
 * AKN_ERR_NOT_FOUND unless the slot is KNOWN, AKN_ERR_NOT_SUPPORTED if its
 * descriptor does not declare them or the board does not wire them,
 * AKN_ERR_BUSY while another owner holds the slot.
 */
akn_err_t akn_module_claim(uint8_t slot, uint32_t caps, const char *owner,
                               akn_module_lease_t *out);
void akn_module_release(const akn_module_lease_t *l);
bool akn_module_lease_valid(const akn_module_lease_t *l);

/* The claimed lines; -1 for a line not claimed. AKN_ERR_STATE on a stale lease. */
akn_err_t akn_module_lease_pins(const akn_module_lease_t *l, int *cs, int *irq0, int *irq1);

/*
 * A claimed slot's device on the shared SPI2 bus. Transactions go through
 * ESP-IDF's bus lock, so they never interleave with the panel or the SD card
 * (ADR-0018 §4). A stale lease makes every transfer AKN_ERR_STATE; its owner
 * still detaches. Not for apps: there is no raw SPI app (SECURITY_SCOPE).
 */
typedef struct akn_module_spi akn_module_spi_t;
akn_err_t akn_module_spi_attach(const akn_module_lease_t *l, uint32_t hz, uint8_t mode,
                                    akn_module_spi_t **out);
akn_err_t akn_module_spi_xfer(akn_module_spi_t *d, const void *tx, void *rx, size_t len);
void akn_module_spi_detach(akn_module_spi_t *d);
