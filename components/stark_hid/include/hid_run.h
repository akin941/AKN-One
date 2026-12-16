/*
 * hid_run.h — the USB-HID runner (TASKS.md STARK-1203, ADR-0036 §4). Pure. A step machine that
 * turns a parsed, policy-checked script into press and release reports on a sink, paced by an
 * injected millisecond clock:
 *   * every keystroke is a press, then one period later a release;
 *   * a report never follows the one before by less than HID_POLICY_REPORT_MS;
 *   * a DELAY starts when it is reached and holds the next report for its length.
 * An abort sends one release report (every key up) and stops, within one period: at once when a
 * report is due, otherwise at the next poll that is due, so the pacing holds for it too. A sink
 * failure (the host gone) stops the run after one attempt at the release. A script that does not
 * pass hid_policy_check() is not run.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hid_report.h"
#include "hid_script.h"

/* Sends one report; false when the host is gone. */
typedef bool (*hid_sink_fn)(void *ctx, const uint8_t report[HID_REPORT_BYTES]);

typedef enum {
    HID_RUN_IDLE = 0,
    HID_RUN_RUNNING,
    HID_RUN_DONE,
    HID_RUN_ABORTED,
    HID_RUN_FAILED, /* the sink refused a report */
} hid_run_state_t;

typedef struct {
    const char *buf;
    const hid_step_t *steps;
    size_t n;
    hid_sink_fn sink;
    void *ctx;
    hid_run_state_t state;
    size_t step;      /* the step in progress */
    uint16_t pos;     /* the character in a TEXT step */
    bool pressed;     /* a key is down: the next report is its release */
    bool aborting;    /* hid_run_abort() asked; the release goes when due */
    uint32_t next_ms; /* the earliest time of the next report or step */
    uint32_t keys;    /* keystrokes pressed so far */
    uint16_t line;    /* the source line in progress */
} hid_run_t;

/* Starts a run of `steps` (as parsed from `buf` into `s`) at `now_ms`. False, and nothing sent,
 * when the script is not accepted by hid_policy_check() or the step array is not the one the
 * parse filled. */
bool hid_run_start(hid_run_t *r, const char *buf, const hid_script_t *s, const hid_step_t *steps,
                   hid_sink_fn sink, void *ctx, uint32_t now_ms);

/* Does whatever is due at `now_ms`: at most one report. Returns the state. */
hid_run_state_t hid_run_poll(hid_run_t *r, uint32_t now_ms);

/* Milliseconds from `now_ms` until something is due (0: poll now). */
uint32_t hid_run_wait_ms(const hid_run_t *r, uint32_t now_ms);

/* Stops a running run: one release report, then HID_RUN_ABORTED, now if a report is due at
 * `now_ms`, else at the next poll (hid_run_wait_ms() says when). No effect otherwise. */
void hid_run_abort(hid_run_t *r, uint32_t now_ms);

/* A short name ("idle", "running", "done", "aborted", "failed"). */
const char *hid_run_state_str(hid_run_state_t st);
