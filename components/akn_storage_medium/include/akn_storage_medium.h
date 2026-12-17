/*
 * akn_storage_medium.h — L1 port: one storage volume at a mount point
 * (TASKS.md AKN-0201/AKN-0002, ADR-0018 §2, ADR-0050).
 *
 * The production implementation (medium_select.c) tries microSD over the
 * shared SPI2 bus first; when no card answers, it mounts the internal-flash
 * wear-levelled FAT "storage" partition instead, so the same upper API works
 * without a card (with a card once fitted) and the partition can be exported
 * raw over USB MSC to a PC (ADR-0051). Tests link a substitute with the same
 * interface; the firmware contains no other implementation and akn_storage
 * sees no switch between them.
 * Only akn_storage calls this, always under its own mutex, so none of
 * these functions is re-entrant.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

typedef struct {
    uint64_t total_bytes;
    uint64_t free_bytes;
} akn_medium_space_t;

/* Short stable name for the mounted backend ("sdspi", "flash-fat"). */
const char *akn_storage_medium_name(void);

/*
 * True while the mounted volume is the internal-flash "storage" partition.
 * Only that volume can be exported over USB MSC (ADR-0051): a microSD card
 * stays the device's, and no card is exported in V1.
 */
bool akn_storage_medium_is_internal_flash(void);

/*
 * Mounts the selected volume at mount_point with room for max_files open
 * files. microSD is tried first (never formatted, ADR-0018 §6); when no card
 * answers and internal flash is enabled, the "storage" wear-levelled FAT
 * partition is mounted instead (formatted if blank/corrupt, ADR-0050/0051).
 * AKN_OK; AKN_ERR_NOT_FOUND when no medium is available; AKN_ERR_NOT_SUPPORTED
 * when a card answers but holds no FAT volume or the flash partition is
 * missing; AKN_ERR_IO otherwise.
 */
akn_err_t akn_storage_medium_mount(const char *mount_point, size_t max_files);

/* Unmounts the volume. Idempotent. */
void akn_storage_medium_unmount(void);

/* While mounted: does the medium still answer? AKN_OK, AKN_ERR_NOT_FOUND
 * (a removed SD card), or AKN_ERR_STATE when nothing is mounted. */
akn_err_t akn_storage_medium_probe(void);

/* While unmounted (ejected): does the selected medium still exist? SD asks
 * the card without mounting it; internal flash checks its partition.
 * AKN_OK, AKN_ERR_NOT_FOUND, or AKN_ERR_STATE while mounted. (AKN-0202) */
akn_err_t akn_storage_medium_present(void);

/* Capacity of the mounted volume; AKN_ERR_STATE when nothing is mounted. */
akn_err_t akn_storage_medium_space(akn_medium_space_t *out);
