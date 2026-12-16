/*
 * stark_hid.h — the USB-HID service (TASKS.md STARK-1205, ADR-0036). The USB stack's one owner:
 * it binds the pure session (hid_session.h) to stark_usb_transport, the clock and the status
 * LED. Nothing here runs at boot: the stack is installed only by stark_hid_arm(), which only
 * the HID app calls (scripts/check_hid_policy.py, STARK-1207).
 *
 * Console lines (`hid:`) carry counts, durations, a hash and reasons, never the script's text
 * (hid_log.h). stark_hid_run() blocks for the whole run: an app worker only, never the UI task.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hid_policy.h"
#include "hid_session.h"
#include "stark_err.h"

typedef struct {
    hid_policy_verdict_t verdict;
    hid_parse_err_t parse_err;
    uint16_t err_line;
    uint32_t lines;
    uint32_t keys;
    uint32_t est_ms;
    uint32_t hash; /* the stream a host should decode (hid_stream_hash) */
} stark_hid_info_t;

/* Copies `len` bytes (at most HID_POLICY_MAX_BYTES; a longer script is refused as "size"
 * without being copied) and checks it. STARK_ERR_STATE unless idle. */
stark_err_t stark_hid_load(const char *data, size_t len, stark_hid_info_t *info);

/* Installs the stack for the loaded, accepted script. STARK_ERR_STATE without one; the
 * transport's error (STARK_ERR_IO) when the stack does not come up. */
stark_err_t stark_hid_arm(void);

/* Uninstalls from any state (a run in progress is aborted first). */
void stark_hid_disarm(void);

/* Follows the host: ARMED until a host mounts the device, then READY. While a run holds the
 * service this returns RUNNING without waiting. */
hid_ses_state_t stark_hid_state(void);

/* The user's confirmation for one run (READY only). */
stark_err_t stark_hid_confirm(void);

/* Line and keystrokes of the run in progress (both 0 when none). Safe from the UI task. */
void stark_hid_progress(uint16_t *line, uint32_t *keys);

/* Asked every millisecond of a run: true ends it (any key, or the app stopping). */
typedef bool (*stark_hid_abort_fn)(void *ctx);

/* Runs the confirmed script to its end: done, `should_abort` true, an unplug or a suspend.
 * The stack is uninstalled and the LED back to its heartbeat when it returns. */
stark_err_t stark_hid_run(stark_hid_abort_fn should_abort, void *ctx, hid_outcome_t *out);
