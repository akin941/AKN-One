/*
 * hid_report.h — boot-protocol keyboard reports (TASKS.md STARK-1201, ADR-0036 §2). Pure. The
 * 8-byte report of the HID specification's appendix B: the modifier byte, a reserved byte and six
 * key slots. STARK ONE presses at most one key at a time, in the first slot.
 */
#pragma once

#include <stdint.h>

#define HID_REPORT_BYTES 8u

/* The report for `mods` (HID_MOD_* bits) held with key `usage` (0: the modifiers alone). */
void hid_report_press(uint8_t mods, uint8_t usage, uint8_t out[HID_REPORT_BYTES]);

/* The release report: every key and modifier up (eight zero bytes). */
void hid_report_release(uint8_t out[HID_REPORT_BYTES]);
