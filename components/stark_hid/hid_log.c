/*
 * hid_log.c — the USB-HID console lines (TASKS.md STARK-1205). See hid_log.h.
 */
#include "hid_log.h"

#include <stdio.h>

static size_t clamp(int n, size_t cap)
{
    if (n < 0) {
        return 0u;
    }
    return ((size_t)n < cap) ? (size_t)n : (cap > 0u ? cap - 1u : 0u);
}

size_t hid_log_loaded(const hid_session_t *s, char *out, size_t cap)
{
    int n;
    if (s->verdict == HID_POLICY_OK) {
        n = snprintf(out, cap, "script lines=%lu keys=%lu est=%lums hash=0x%08lx",
                     (unsigned long)s->script.lines, (unsigned long)s->script.keys,
                     (unsigned long)hid_policy_estimate_ms(&s->script), (unsigned long)s->hash);
    } else if (s->verdict == HID_POLICY_INVALID) {
        n = snprintf(out, cap, "run refused: %s line %u", hid_parse_err_str(s->script.err),
                     (unsigned)s->script.err_line);
    } else {
        n = snprintf(out, cap, "run refused: %s", hid_policy_str(s->verdict));
    }
    return clamp(n, cap);
}

size_t hid_log_outcome(const hid_outcome_t *o, char *out, size_t cap)
{
    int n;
    if (o->end == HID_END_DONE) {
        n = snprintf(out, cap, "run done keys=%lu ms=%lu", (unsigned long)o->keys,
                     (unsigned long)o->ms);
    } else {
        n = snprintf(out, cap, "run aborted line=%u keys=%lu (%s)", (unsigned)o->line,
                     (unsigned long)o->keys, hid_end_str(o->end));
    }
    return clamp(n, cap);
}
