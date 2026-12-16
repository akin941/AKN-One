/*
 * hid_session.h — the USB-HID session (TASKS.md STARK-1205, ADR-0036 §3-4, §6). Pure: the port
 * (install, uninstall, host state, send, the busy LED) is injected, so the same state machine
 * runs over stark_usb_transport on the target and a fake on the host.
 *
 *   IDLE --load (policy OK)--> IDLE --arm--> ARMED <--host--> READY --confirm, start--> RUNNING
 *   RUNNING --done | key | unplug | suspend | disarm--> IDLE (stack uninstalled, LED off)
 *
 * A script is loaded only while idle and is armed only when the policy accepted it. One
 * confirmation allows one start, and only while the host has the device mounted. Any end of a
 * run sends the runner's release report, then uninstalls the stack. Arming never sends a report.
 */
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "hid_policy.h"
#include "hid_report.h"
#include "hid_run.h"
#include "hid_script.h"
#include "stark_err.h"

typedef enum {
    HID_HOST_NONE = 0,
    HID_HOST_MOUNTED,
    HID_HOST_SUSPENDED,
} hid_host_t;

typedef struct {
    stark_err_t (*install)(void *ctx);
    void (*uninstall)(void *ctx);
    hid_host_t (*host)(void *ctx);
    bool (*send)(void *ctx, const uint8_t report[HID_REPORT_BYTES]);
    void (*busy)(void *ctx, bool on); /* the status LED, on for the whole run */
    void *ctx;
} hid_port_t;

typedef enum {
    HID_SES_IDLE = 0,
    HID_SES_ARMED,   /* the stack installed, no host */
    HID_SES_READY,   /* a host mounted the device */
    HID_SES_RUNNING, /* typing */
} hid_ses_state_t;

typedef enum {
    HID_END_NONE = 0,
    HID_END_DONE,    /* every step typed */
    HID_END_KEY,     /* the user aborted */
    HID_END_UNPLUG,  /* the host went away */
    HID_END_SUSPEND, /* the host suspended the bus */
    HID_END_DISARM,  /* disarmed while running */
} hid_end_t;

typedef struct {
    hid_end_t end;
    uint32_t keys; /* keystrokes pressed */
    uint32_t ms;   /* from start to the last report */
    uint16_t line; /* the line in progress when it ended */
} hid_outcome_t;

typedef struct {
    hid_port_t port;
    hid_ses_state_t state;
    hid_step_t *steps;
    size_t cap;
    const char *buf;
    hid_script_t script;
    hid_policy_verdict_t verdict;
    bool loaded;
    bool confirmed;
    uint32_t hash; /* the expected stream (hid_stream_hash) */
    hid_run_t run;
    uint32_t started_ms;
    hid_end_t pending;
    bool has_outcome;
    hid_outcome_t outcome;
} hid_session_t;

#define HID_HASH_OFFSET 2166136261u /* FNV-1a, 32-bit */

/* The hash of what a host decodes from a press of (mods, usage), added to `h`: the character
 * for a printable key with or without Shift, '\n' for Enter, '\t' for Tab, else the bytes 0x01,
 * mods, usage (the fake host's rule, ADR-0037 §3). */
uint32_t hid_stream_add(uint32_t h, uint8_t mods, uint8_t usage);

/* The stream hash a host should decode from a parsed script's steps. */
uint32_t hid_stream_hash(const char *buf, const hid_step_t *steps, size_t n);

void hid_session_init(hid_session_t *s, const hid_port_t *port, hid_step_t *steps, size_t cap);

/* Parses and checks `len` bytes of `buf` (kept by the caller until the next load). Idle only:
 * STARK_ERR_STATE otherwise. The verdict is in s->verdict; STARK_OK means it was examined, not
 * that it was accepted. */
stark_err_t hid_session_load(hid_session_t *s, const char *buf, size_t len);

/* Installs the stack. STARK_ERR_STATE unless idle with an accepted script; the port's error
 * when the install fails (the session stays idle). */
stark_err_t hid_session_arm(hid_session_t *s);

/* The user's confirmation for one run. STARK_ERR_STATE unless READY. */
stark_err_t hid_session_confirm(hid_session_t *s);

/* Starts the confirmed run, consuming the confirmation. STARK_ERR_STATE unless READY and
 * confirmed. */
stark_err_t hid_session_start(hid_session_t *s, uint32_t now_ms);

/* The user's abort key while running. */
void hid_session_abort(hid_session_t *s, uint32_t now_ms);

/* Disarms from any state: a running run is aborted first (HID_END_DISARM). */
void hid_session_disarm(hid_session_t *s, uint32_t now_ms);

/* Follows the host and drives a run. Returns the state after it. */
hid_ses_state_t hid_session_tick(hid_session_t *s, uint32_t now_ms);

/* Milliseconds until the next tick has something to do while running (0 otherwise). */
uint32_t hid_session_wait_ms(const hid_session_t *s, uint32_t now_ms);

/* The last run's outcome, once: true and *out filled after a run ended. */
bool hid_session_take_outcome(hid_session_t *s, hid_outcome_t *out);

const char *hid_end_str(hid_end_t end);
const char *hid_ses_state_str(hid_ses_state_t st);
