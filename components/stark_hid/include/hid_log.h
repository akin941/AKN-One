/*
 * hid_log.h — the USB-HID console lines (TASKS.md STARK-1205, ADR-0036 §6). Pure. Every line
 * is built from counts, durations, a hash and a reason: none takes the script's text, so none
 * can print it. stark_hid.c prints them under the `hid` tag.
 */
#pragma once

#include <stddef.h>

#include "hid_session.h"

/* "script lines=N keys=N est=Nms hash=0x..." for an accepted script, or
 * "run refused: <reason>" (the policy's, or the parser's with its line). */
size_t hid_log_loaded(const hid_session_t *s, char *out, size_t cap);

/* "run done keys=N ms=N" or "run aborted line=N keys=N (key|unplug|suspend|disarm)". */
size_t hid_log_outcome(const hid_outcome_t *o, char *out, size_t cap);
