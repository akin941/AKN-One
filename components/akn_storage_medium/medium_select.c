/*
 * medium_select.c — the production storage medium (akn_storage_medium.h):
 * microSD first, internal flash when no card answers (TASKS.md AKN-0002,
 * ADR-0050). The choice is made here; akn_storage and every app see the same
 * interface and behave the same on either medium.
 */
#include "akn_storage_medium.h"
#include <stdbool.h>
#include "akn_board.h"
#include "medium_backends.h"
#include "medium_select_core.h"
#include "sdkconfig.h"

typedef enum {
    MEDIUM_NONE,
    MEDIUM_SD,
    MEDIUM_FLASH,
} medium_kind_t;

static akn_medium_select_t s_select;
static medium_kind_t s_kind = MEDIUM_NONE; /* last mounted (or attempted) medium */
static bool s_mounted;

const char *akn_storage_medium_name(void)
{
    if (s_kind == MEDIUM_SD) {
        return medium_sd_name();
    }
    if (s_kind == MEDIUM_FLASH) {
        return medium_flash_name();
    }
    return "none";
}

bool akn_storage_medium_is_internal_flash(void)
{
    return s_mounted && s_kind == MEDIUM_FLASH;
}

akn_err_t akn_storage_medium_mount(const char *mount_point, size_t max_files)
{
    if (mount_point == NULL || max_files == 0) {
        return AKN_ERR_INVALID_ARG;
    }
    if (s_mounted) {
        return AKN_ERR_STATE;
    }
    akn_err_t sd_result = AKN_ERR_NOT_FOUND;
    if (akn_board_pins()->sd_cs >= 0) {
        sd_result = medium_sd_mount(mount_point, max_files);
        akn_medium_select_note_sd_result(&s_select, sd_result);
        if (sd_result == AKN_OK) {
            s_kind = MEDIUM_SD;
            s_mounted = true;
            return AKN_OK;
        }
    }
    if (akn_medium_select_fallback(&s_select, sd_result,
                                   CONFIG_AKN_STORAGE_INTERNAL_FLASH != 0)) {
        akn_err_t flash_result = medium_flash_mount(mount_point, max_files);
        if (flash_result == AKN_OK) {
            s_kind = MEDIUM_FLASH;
            s_mounted = true;
            return AKN_OK;
        }
        return flash_result;
    }
    return sd_result;
}

void akn_storage_medium_unmount(void)
{
    if (s_kind == MEDIUM_SD) {
        medium_sd_unmount();
    } else if (s_kind == MEDIUM_FLASH) {
        medium_flash_unmount();
    }
    s_mounted = false;
}

akn_err_t akn_storage_medium_probe(void)
{
    if (!s_mounted) {
        return AKN_ERR_STATE;
    }
    if (s_kind == MEDIUM_SD) {
        return medium_sd_probe();
    }
    return medium_flash_probe();
}

akn_err_t akn_storage_medium_present(void)
{
    if (s_mounted) {
        return AKN_ERR_STATE;
    }
    if (s_kind == MEDIUM_SD) {
        return medium_sd_present();
    }
    if (s_kind == MEDIUM_FLASH) {
        return medium_flash_present();
    }
    return AKN_ERR_STATE;
}

akn_err_t akn_storage_medium_space(akn_medium_space_t *out)
{
    if (out == NULL) {
        return AKN_ERR_INVALID_ARG;
    }
    if (!s_mounted) {
        return AKN_ERR_STATE;
    }
    if (s_kind == MEDIUM_SD) {
        return medium_sd_space(out);
    }
    return medium_flash_space(out);
}
