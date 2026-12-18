/*
 * node_pmkid_save.h — save captured .22000 lines from the Node: Link PMKID
 * tool into captures/node_pmkid_NNNN.22000 (TASKS.md AKN-0032, ADR-0079).
 * Atomic write through the storage API followed by byte-exact read-back
 * validation; logs never contain SSID/BSSID/key material.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "akn_err.h"
#include "node_link.h"

#define NODE_PMKID_SAVE_NAME_MAX 32u
#define NODE_PMKID_SAVE_PATH_MAX 64u

/*
 * Find the next free node_pmkid_NNNN.22000 index in captures/ and write every
 * finding's line (newline-terminated) to that file, then read it back and
 * compare byte-for-byte. Returns AKN_ERR_INVALID_ARG for NULL/empty findings,
 * AKN_ERR_BUSY while storage is exported, AKN_ERR_STATE when not mounted,
 * AKN_ERR_NO_SPACE past 9999 files, or the storage error. path_out receives
 * "captures/node_pmkid_NNNN.22000" when it fits; saved_count the line count.
 */
akn_err_t node_pmkid_save_findings(const node_link_pmkid_t *pmkid, char *path_out,
                                   size_t path_cap, uint32_t *saved_count);

/* True when a captures/ file name is node_pmkid_NNNN.22000 (NNNN 0001..9999). */
bool node_pmkid_save_parse_name(const char *name, uint32_t *index);
