/*
 * hid_record.h — the USB-HID run record (TASKS.md STARK-1206, ADR-0036 §6, docs/hid-format.md).
 * Pure. One run, written to the user's card as logs/hid_NNNN.txt:
 *
 *   # stark-one hid run v1
 *   script name=<file> bytes=<n> hash=0x<FNV-1a of the file> lines=<n> keys=<n>
 *   run end=<done|key|unplug|suspend|disarm> keys=<n> ms=<n> line=<n> stream=0x<hash>
 *   -- end --
 *
 * What ran, never what was typed: the script's content is not in the record.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "hid_session.h"
#include "stark_err.h"

#define HID_RECORD_LINE       128u /* a line and its NUL; no line is longer */
#define HID_RECORD_NAME_MAX   13u  /* "hid_9999.txt" and its NUL */
#define HID_RECORD_NUMBER_MAX 9999u
#define HID_RECORD_HEADER     "# stark-one hid run v1"

typedef struct {
    const char *script; /* the script's file name (a storage name: [A-Za-z0-9._-]) */
    uint32_t bytes;     /* its size */
    uint32_t file_hash; /* FNV-1a of its bytes */
    uint32_t lines;
    uint32_t keys;        /* the script's keystrokes */
    uint32_t stream_hash; /* the stream a host should decode (hid_stream_hash) */
    hid_outcome_t outcome;
} hid_record_src_t;

/* Line `*cursor` (0 first) into out, *len its length with the newline, and advances the cursor;
 * *len 0 after the last line. STARK_ERR_INVALID_ARG for a missing argument or n too small. */
stark_err_t hid_record_line(const hid_record_src_t *src, uint32_t *cursor, char *out, size_t n,
                            size_t *len);

/* "hid_NNNN.txt" for 1..9999. */
stark_err_t hid_record_name(uint32_t number, char *out, size_t n);

/* NNNN of a "hid_NNNN.txt" name, 0 for any other name. */
uint32_t hid_record_name_number(const char *name);

/* The name after the highest one in use; STARK_ERR_NO_SPACE past 9999. */
stark_err_t hid_record_name_next(uint32_t highest, char *out, size_t n);

/* FNV-1a over n bytes, continuing from h (HID_HASH_OFFSET to start). */
uint32_t hid_record_hash(uint32_t h, const void *buf, size_t n);
