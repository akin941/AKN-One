/*
 * medium_select_core.c — the medium selection policy (medium_select_core.h).
 * Pure.
 */
#include "medium_select_core.h"

void akn_medium_select_init(akn_medium_select_t *s)
{
    s->sd_seen = false;
}

void akn_medium_select_note_sd_result(akn_medium_select_t *s, akn_err_t sd_result)
{
    if (sd_result == AKN_OK || sd_result == AKN_ERR_NOT_SUPPORTED) {
        s->sd_seen = true;
    }
}

bool akn_medium_select_fallback(const akn_medium_select_t *s, akn_err_t sd_result,
                                bool flash_enabled)
{
    if (!flash_enabled || s->sd_seen) {
        return false;
    }
    return sd_result == AKN_ERR_NOT_FOUND || sd_result == AKN_ERR_IO;
}
