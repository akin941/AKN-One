/*
 * ui_port_storage.h — host UI test port: a akn_storage backend whose
 * state the test sets, so the Storage app and the composition root's
 * storage bridge run on the host (TASKS.md AKN-0202).
 */
#pragma once

#include "akn_storage.h"

/* Sets the state akn_storage_state() reports and publishes it as
 * AKN_SYS_STORAGE, as the storage task would. */
void ui_port_storage_set(akn_storage_state_t state, uint64_t total, uint64_t free_bytes);
int ui_port_storage_ejects(void); /* akn_storage_request_eject() calls */
int ui_port_storage_mounts(void); /* akn_storage_request_mount() calls */
int ui_port_storage_exports(void); /* akn_storage_request_export() calls */
int ui_port_storage_export_stops(void); /* akn_storage_request_export_stop() calls */
/* Sets what akn_storage_export_result() reports (default AKN_OK). */
void ui_port_storage_set_export_result(akn_err_t err);

/* A small in-memory captures/ directory (AKN-0306): files the test adds
 * are listed, read and written back through the akn_storage file API while
 * the state is MOUNTED. Other directories stay empty. */
void ui_port_storage_add_file(const char *name, const char *text);
void ui_port_storage_clear_files(void);
/* Per-file byte limit for the in-memory card (default 2048). */
void ui_port_storage_set_text_max(size_t n);
/* The text of a captures/ file, or NULL. */
const char *ui_port_storage_file(const char *name);
/* AKN-0005: the same in another directory (logs/, captures/, ...), so the
 * Wi-Fi survey save/read-back runs against the in-memory card. */
void ui_port_storage_add_file_in(akn_dir_t dir, const char *name, const char *text);
const char *ui_port_storage_file_in(akn_dir_t dir, const char *name);
