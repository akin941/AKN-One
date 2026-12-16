/*
 * hid_policy.h — the USB-HID output policy (TASKS.md STARK-1202, ADR-0036 §4, SECURITY_SCOPE
 * §4.8). Pure. Fixed constants, not settings: a parsed script is checked against every limit
 * before the keyboard may be armed, and the run's duration is estimated from the report period.
 * scripts/check_hid_policy.py (STARK-1207) holds these values to the ADR's.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#include "hid_script.h"

#define HID_POLICY_MAX_BYTES    4096u
#define HID_POLICY_MAX_LINES    256u
#define HID_POLICY_MAX_KEYS     2048u
#define HID_POLICY_MAX_DELAY_MS 10000u
#define HID_POLICY_MAX_RUN_MS   120000u
#define HID_POLICY_REPORT_MS    10u /* at most one report per period */

typedef enum {
    HID_POLICY_OK = 0,
    HID_POLICY_SIZE,     /* over HID_POLICY_MAX_BYTES */
    HID_POLICY_LINES,    /* over HID_POLICY_MAX_LINES */
    HID_POLICY_KEYS,     /* over HID_POLICY_MAX_KEYS */
    HID_POLICY_DELAY,    /* one DELAY over HID_POLICY_MAX_DELAY_MS */
    HID_POLICY_DURATION, /* the estimate over HID_POLICY_MAX_RUN_MS */
    HID_POLICY_INVALID,  /* the script did not parse */
} hid_policy_verdict_t;

/* The file's size alone, checked before it is read. */
hid_policy_verdict_t hid_policy_check_size(size_t bytes);

/* Every limit, in the order above; the first one broken is the verdict. */
hid_policy_verdict_t hid_policy_check(const hid_script_t *s);

/* The run's duration: two reports (press, release) per keystroke, plus the delays. */
uint32_t hid_policy_estimate_ms(const hid_script_t *s);

/* A short reason ("size", "lines", "keystrokes", "delay", "duration", "invalid"; "ok"). */
const char *hid_policy_str(hid_policy_verdict_t v);
