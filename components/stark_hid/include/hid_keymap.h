/*
 * hid_keymap.h — the USB-HID key map (TASKS.md STARK-1201, ADR-0036 §5). Pure. Printable ASCII
 * through the US layout to a keyboard-page (0x07) usage and a shift flag, and the key names a
 * `stark-hid v1` script may use in `KEY` combinations. Clean-room from the USB HID Usage Tables;
 * scripts/gen_hid_vectors.py is the independent reference.
 *
 * Only the US layout exists (ADR-0036 §5); another layout is a revisit, not a setting.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Modifier bits of the boot-keyboard report's first byte (left-hand keys). */
#define HID_MOD_CTRL  0x01u
#define HID_MOD_SHIFT 0x02u
#define HID_MOD_ALT   0x04u
#define HID_MOD_GUI   0x08u

typedef struct {
    uint8_t usage; /* keyboard page 0x07 */
    bool shift;    /* typed with Shift held */
} hid_key_t;

/* A printable ASCII character (0x20-0x7E) as typed on a US keyboard. False, and *out untouched,
 * for a control byte or a byte >= 0x7F. */
bool hid_keymap_ascii(char c, hid_key_t *out);

/* A key name of `len` bytes, case-insensitive: ENTER, ESC, BACKSPACE, TAB, SPACE, INSERT, HOME,
 * PGUP, DELETE, END, PGDN, RIGHT, LEFT, DOWN, UP, F1-F12, a single letter or digit, or a
 * modifier (CTRL, SHIFT, ALT, GUI). A key sets *usage and clears *mod; a modifier sets *mod to
 * its bit and clears *usage. False for anything else, outputs untouched. */
bool hid_keymap_name(const char *name, size_t len, uint8_t *usage, uint8_t *mod);

/* The reverse of hid_keymap_ascii(): the printable character a press of `usage` with `mods`
 * types (mods 0 or HID_MOD_SHIFT only). False, *out untouched, for anything else. */
bool hid_keymap_char(uint8_t mods, uint8_t usage, char *out);
