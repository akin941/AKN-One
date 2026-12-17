/*
 * storage_ui.h — the composition root's bridge from storage to the UI
 * (TASKS.md AKN-0202). akn_storage (L3) may not call akn_ui (L4), so
 * main maps AKN_SYS_STORAGE events onto the status-bar glyph and the
 * "SD card removed" alert.
 */
#pragma once

#include "akn_err.h"

/* Subscribes to the bus. Call after akn_ui_init() and before
 * akn_storage_init(), so even the first state is shown. */
akn_err_t storage_ui_init(void);
