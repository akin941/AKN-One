/*
 * hid_script.h — the `stark-hid v1` script parser (TASKS.md STARK-1202, ADR-0036 §5). Pure.
 *
 * The format, one command per line:
 *   # stark-hid v1        the header, exactly, on line 1
 *   # anything            a comment (after line 1)
 *   TEXT <rest of line>   types the rest of the line (printable ASCII, US layout)
 *   ENTER | TAB           one key
 *   KEY <combo>           modifiers and at most one key joined by '+', e.g. KEY CTRL+ALT+T
 *   DELAY <ms>            waits 1-65535 ms (hid_policy caps it lower)
 * Blank lines are skipped and a trailing CR is ignored. Commands are upper case; key names are
 * not case-sensitive. There is deliberately no loop, repeat, include or jump: anything else is
 * HID_PARSE_UNKNOWN.
 *
 * A TEXT step points into the caller's buffer, which must outlive the step list.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define HID_SCRIPT_HEADER   "# stark-hid v1"
#define HID_SCRIPT_LINE_MAX 255u /* bytes, without the line ending */

typedef enum {
    HID_STEP_TEXT = 0,
    HID_STEP_KEY,
    HID_STEP_DELAY,
} hid_step_kind_t;

typedef struct {
    uint8_t kind;  /* hid_step_kind_t */
    uint8_t mods;  /* KEY: HID_MOD_* bits */
    uint8_t usage; /* KEY: the key's usage, 0 for modifiers alone */
    uint16_t line; /* 1-based source line */
    uint16_t off;  /* TEXT: offset of the text in the buffer */
    uint16_t len;  /* TEXT: its length */
    uint16_t ms;   /* DELAY */
} hid_step_t;

typedef enum {
    HID_PARSE_OK = 0,
    HID_PARSE_HEADER,    /* line 1 is not the header */
    HID_PARSE_UNKNOWN,   /* not a command */
    HID_PARSE_ARGS,      /* a missing or unexpected argument */
    HID_PARSE_BYTE,      /* a control or non-ASCII byte */
    HID_PARSE_COMBO,     /* a bad KEY combination */
    HID_PARSE_DELAY,     /* not a number 1-65535 */
    HID_PARSE_LONG_LINE, /* over HID_SCRIPT_LINE_MAX bytes */
    HID_PARSE_TOO_BIG,   /* over 65535 bytes: offsets would not fit */
} hid_parse_err_t;

typedef struct {
    hid_parse_err_t err;
    uint16_t err_line;     /* the failing line, 0 when OK */
    size_t n;              /* steps stored */
    bool overflow;         /* more steps than the caller's array held (the rest not stored) */
    uint32_t bytes;        /* the buffer's length */
    uint32_t lines;        /* physical lines, a final newline not counting one more */
    uint32_t keys;         /* keystrokes: one per TEXT character and per key step */
    uint32_t delay_ms;     /* all delays */
    uint32_t max_delay_ms; /* the longest single delay */
} hid_script_t;

/* Parses len bytes into at most cap steps. On an error, out->err and out->err_line name the
 * first failing line and the counts are partial. Returns out->err. */
hid_parse_err_t hid_script_parse(const char *buf, size_t len, hid_step_t *steps, size_t cap,
                                 hid_script_t *out);

/* A short reason for an error ("header", "unknown command", ...). */
const char *hid_parse_err_str(hid_parse_err_t err);
