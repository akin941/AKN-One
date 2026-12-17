/*
 * akn_storage_medium.h — L1 port: one FAT volume at a mount point
 * (TASKS.md AKN-0201, ADR-0018 §2).
 *
 * The production implementation is microSD over the shared SPI2 bus
 * (medium_sdspi.c). Tests link a substitute with the same interface; the
 * firmware contains no other implementation and no switch between them.
 * Only akn_storage calls this, always under its own mutex, so none of
 * these functions is re-entrant.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include "akn_err.h"

typedef struct {
    uint64_t total_bytes;
    uint64_t free_bytes;
} akn_medium_space_t;

/* Short stable name for logs ("sdspi"). */
const char *akn_storage_medium_name(void);

/*
 * Mounts the volume at mount_point with room for max_files open files.
 * AKN_OK; AKN_ERR_NOT_FOUND when no card answers; AKN_ERR_NOT_SUPPORTED
 * when a card answers but holds no FAT volume; AKN_ERR_IO otherwise. Never
 * formats anything (ADR-0018 §6).
 */
akn_err_t akn_storage_medium_mount(const char *mount_point, size_t max_files);

/* Unmounts and releases the card. Idempotent. */
void akn_storage_medium_unmount(void);

/* While mounted: does the card still answer? AKN_OK, AKN_ERR_NOT_FOUND,
 * or AKN_ERR_STATE when nothing is mounted. */
akn_err_t akn_storage_medium_probe(void);

/* While unmounted (ejected): does a card answer at all? Initialises the
 * card without mounting it. AKN_OK, AKN_ERR_NOT_FOUND, or AKN_ERR_STATE
 * while mounted. (AKN-0202) */
akn_err_t akn_storage_medium_present(void);

/* Capacity of the mounted volume; AKN_ERR_STATE when nothing is mounted. */
akn_err_t akn_storage_medium_space(akn_medium_space_t *out);
