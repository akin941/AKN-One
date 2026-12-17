/*
 * medium_backends.h — private to akn_storage_medium: the two selectable
 * backends behind akn_storage_medium.h (TASKS.md AKN-0002, ADR-0050).
 *
 * medium_sdspi.c implements the microSD-over-SPI2 backend; medium_flash_fat.c
 * implements the internal-flash wear-levelled FAT backend. medium_select.c chooses
 * between them and is the only code that exports the public interface.
 * None of these functions is re-entrant.
 */
#pragma once

#include <stddef.h>
#include "akn_storage_medium.h"

/* microSD over the shared SPI2 bus (FAT). */
const char *medium_sd_name(void);
akn_err_t medium_sd_mount(const char *mount_point, size_t max_files);
void medium_sd_unmount(void);
akn_err_t medium_sd_probe(void);
akn_err_t medium_sd_present(void);
akn_err_t medium_sd_space(akn_medium_space_t *out);

/* Internal flash: the "storage" wear-levelled FAT partition (ADR-0051). */
const char *medium_flash_name(void);
akn_err_t medium_flash_mount(const char *mount_point, size_t max_files);
void medium_flash_unmount(void);
akn_err_t medium_flash_probe(void);
akn_err_t medium_flash_present(void);
akn_err_t medium_flash_space(akn_medium_space_t *out);
