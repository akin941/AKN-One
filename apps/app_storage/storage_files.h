/*
 * storage_files.h — the Storage app's file manager and log export
 * (TASKS.md AKN-0018 AC 1/2): screens for the active storage volume
 * (directory list, sorted file list with sizes, text preview, rename,
 * confirmed delete) and the ring-to-file log export (logs/export_NNNN.txt).
 * Every file operation runs on the app worker; the UI only renders results.
 */
#pragma once

#include <stdint.h>
#include "akn_app.h"

/* Pushes the file manager root (the five storage directories). */
void storage_files_open(void);

/* Starts the log-ring export to logs/export_NNNN.txt on the app worker.
 * Refuses at once (logged and alerted) while storage is absent/exported. */
void storage_log_export_start(void);

/* Root-screen notification handler for the export result: returns true
 * when `arg` was the export notification (shows the result alert). */
bool storage_files_root_notify(akn_screen_t *self, int32_t arg);
