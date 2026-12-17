/*
 * akn_hid.h — the USB-HID service (TASKS.md AKN-1205, ADR-0036). The USB stack's one owner:
 * it binds the pure session (hid_session.h) to akn_usb_transport, the clock and the status
 * LED. Nothing here runs at boot: the stack is installed only by akn_hid_arm(), which only
 * the HID app calls (scripts/check_hid_policy.py, AKN-1207).
 *
 * Console lines (`hid:`) carry counts, durations, a hash and reasons, never the script's text
 * (hid_log.h). akn_hid_run() blocks for the whole run: an app worker only, never the UI task.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hid_policy.h"
#include "hid_session.h"
#include "akn_err.h"

typedef struct {
    hid_policy_verdict_t verdict;
    hid_parse_err_t parse_err;
    uint16_t err_line;
    uint32_t lines;
    uint32_t keys;
    uint32_t est_ms;
    uint32_t hash; /* the stream a host should decode (hid_stream_hash) */
} akn_hid_info_t;

/* Copies `len` bytes (at most HID_POLICY_MAX_BYTES; a longer script is refused as "size"
 * without being copied) and checks it. AKN_ERR_STATE unless idle. */
akn_err_t akn_hid_load(const char *data, size_t len, akn_hid_info_t *info);

/* Installs the stack for the loaded, accepted script. AKN_ERR_STATE without one; the
 * transport's error (AKN_ERR_IO) when the stack does not come up. */
akn_err_t akn_hid_arm(void);

/* Uninstalls from any state (a run in progress is aborted first). */
void akn_hid_disarm(void);

/* Follows the host: ARMED until a host mounts the device, then READY. While a run holds the
 * service this returns RUNNING without waiting. */
hid_ses_state_t akn_hid_state(void);

/* The user's confirmation for one run (READY only). */
akn_err_t akn_hid_confirm(void);

/* Line and keystrokes of the run in progress (both 0 when none). Safe from the UI task. */
void akn_hid_progress(uint16_t *line, uint32_t *keys);

/* Asked every millisecond of a run: true ends it (any key, or the app stopping). */
typedef bool (*akn_hid_abort_fn)(void *ctx);

/* Runs the confirmed script to its end: done, `should_abort` true, an unplug or a suspend.
 * The stack is uninstalled and the LED back to its heartbeat when it returns. */
akn_err_t akn_hid_run(akn_hid_abort_fn should_abort, void *ctx, hid_outcome_t *out);
