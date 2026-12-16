/*
 * lf_log.h — the LF read file, logs/lf_NNNN.txt (TASKS.md STARK-1106, docs/lf-format.md). Pure:
 * lines from a read and a scan, the file names and their numbering, and the read-back checksum.
 * The file is the user's own record on their own card; nothing here prints to the console.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "lf_session.h"
#include "stark_err.h"

#define LF_LOG_LINE       96u /* a line and its NUL; no line is longer */
#define LF_LOG_NAME_MAX   12u /* "lf_9999.txt" and its NUL */
#define LF_LOG_NUMBER_MAX 9999u
#define LF_LOG_HASH_INIT  2166136261u
#define LF_LOG_HEADER     "# stark-one lf read v1"

typedef struct {
    const lf_tag_t *tag;    /* NULL or kind NONE: "tag none" */
    const lf_ow_dev_t *dev; /* the scan's devices */
    size_t ndev;
    int scanned; /* 0: no scan was made ("onewire none") */
} lf_log_src_t;

/*
 * The next line at *cursor into out[n] with its '\n', length in *len; *len is 0 at the end.
 * Order: the header; "tag ..."; "onewire devices=<n>" (or "onewire none"); one "dev ..." per
 * device; "-- end --". STARK_ERR_INVALID_ARG for a missing argument or n < LF_LOG_LINE.
 */
stark_err_t lf_log_line(const lf_log_src_t *src, uint32_t *cursor, char *out, size_t n,
                        size_t *len);

/* "lf_0042.txt" for 42 (1..9999). */
stark_err_t lf_log_name(uint32_t number, char *out, size_t n);

/* The number of an "lf_NNNN.txt" name, or 0 for any other name. */
uint32_t lf_log_name_number(const char *name);

/* The name after the highest existing number; STARK_ERR_NO_SPACE after 9999. */
stark_err_t lf_log_name_next(uint32_t highest, char *out, size_t n);

/* FNV-1a, 32 bits, continued from h. */
uint32_t lf_log_hash(uint32_t h, const void *buf, size_t n);
