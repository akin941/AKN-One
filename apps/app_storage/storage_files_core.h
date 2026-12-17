/*
 * storage_files_core.h — pure core of the Storage app's file manager
 * (TASKS.md AKN-0018 AC 1/2/5): directory entries and ordering, name
 * validation, size/space formatting, text-preview rules (binary detection,
 * line splitting, wrapping, bounds), log-export naming and storage-state
 * wording. No ESP-IDF and no storage/service call; host-tested.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "akn_storage.h"

#define FM_ENTRY_NAME_MAX 32
#define FM_MAX_ENTRIES    64
#define FM_PREVIEW_BYTES  4096u /* first N KB read and previewed */
#define FM_PREVIEW_LINES  96u
#define FM_LINE_CHARS     52u /* 50 cells on 320 px + NUL */

typedef struct {
    char name[FM_ENTRY_NAME_MAX + 1];
    uint32_t size;
} fm_entry_t;

/* Sorts entries by name, ASCII case-insensitively, ties broken by the raw
 * name so the order is total and deterministic. */
void fm_entry_sort(fm_entry_t *entries, size_t n);

/* 1..32 characters of [A-Za-z0-9._-], no leading '.', no trailing ".tmp"
 * (the storage service's rule for a file name). */
bool fm_name_valid(const char *name);

/* Human-readable size: "0 B", "999 B", "1.0 KB", "10.2 KB", "1.5 MB". */
void fm_format_size(uint32_t bytes, char *buf, size_t n);

/* Volume space: "48.0/64.0 MB free" (or kB below 1 MB). */
void fm_format_space(uint64_t free_bytes, uint64_t total_bytes, char *buf, size_t n);

/* Directory name for logs/rows: "captures", "logs", "apps", "config",
 * "scripts"; "?" for an invalid value. */
const char *fm_dir_label(akn_dir_t dir);

/* Honest file-manager status: NULL while mounted, otherwise the two words
 * the UI and logs use ("storage exported over USB", "storage unavailable"). */
const char *fm_storage_note(akn_storage_state_t state);

/* "export_0001.txt" for 1..9999; false outside that range or small buffer. */
bool fm_export_name(unsigned number, char *out, size_t n);
/* Parses "export_NNNN.txt" back to 1..9999, or 0 when it is not one. */
unsigned fm_export_parse(const char *name);

#define FM_EXPORT_HEADER "akn-log-export 1\n"
#define FM_EXPORT_EMPTY  "(no log lines)\n"

typedef struct {
    char lines[FM_PREVIEW_LINES][FM_LINE_CHARS];
    size_t count;     /* lines filled in `lines` */
    bool binary;      /* a NUL/control byte (other than TAB/CR/LF) was seen */
    bool truncated;   /* the first FM_PREVIEW_BYTES or the line cap cut it */
} fm_preview_t;

/*
 * Builds the text preview of `data` (the first `len` bytes of a file whose
 * full size is `file_size`). When a NUL or control byte outside TAB/CR/LF
 * is present the file is marked binary and no lines are produced. Otherwise
 * CR/LF lines are split (tabs shown as one space), long lines wrapped at
 * `cols` cells, at most FM_PREVIEW_LINES stored; `truncated` is set when
 * file_size > len or the line cap was reached. `cols` is clamped to
 * 1..FM_LINE_CHARS-1 (<=0 uses 36).
 */
void fm_preview_build(const uint8_t *data, size_t len, uint32_t file_size, int cols,
                      fm_preview_t *out);
