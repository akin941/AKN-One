/*
 * medium_select_core.h — private to akn_storage_medium: the pure policy that
 * decides when an SD mount failure falls back to internal flash (TASKS.md
 * AKN-0002 AC 3, ADR-0050). No ESP-IDF; host-tested.
 *
 * Selection is automatic at init: microSD is tried first; when no card
 * answers, the internal-flash partition is mounted instead. Once an SD card
 * has answered (mounted, or answered without a usable FAT), the policy never
 * silently switches to flash: a removed card stays a visible removal and the
 * same card is mounted again when reinserted.
 */
#pragma once

#include <stdbool.h>
#include "akn_err.h"

typedef struct {
    bool sd_seen; /* a card has answered at least once in this boot */
} akn_medium_select_t;

void akn_medium_select_init(akn_medium_select_t *s);

/* Records the outcome of an SD mount attempt. A mount success or an
 * answered-but-unusable card (no FAT) marks the card as seen; a missing or
 * silent card does not. */
void akn_medium_select_note_sd_result(akn_medium_select_t *s, akn_err_t sd_result);

/* True when the SD result allows the internal-flash fallback: the card did
 * not answer (NOT_FOUND, or an I/O failure while bringing the card up), no
 * card has answered earlier, and internal flash is enabled. A card that
 * answered without a usable FAT (NOT_SUPPORTED) never falls back. */
bool akn_medium_select_fallback(const akn_medium_select_t *s, akn_err_t sd_result,
                                bool flash_enabled);
