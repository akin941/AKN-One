/*
 * hid_policy.c — the USB-HID output policy (TASKS.md STARK-1202, ADR-0036 §4). See hid_policy.h.
 */
#include "hid_policy.h"

hid_policy_verdict_t hid_policy_check_size(size_t bytes)
{
    return bytes > HID_POLICY_MAX_BYTES ? HID_POLICY_SIZE : HID_POLICY_OK;
}

uint32_t hid_policy_estimate_ms(const hid_script_t *s)
{
    return s->keys * 2u * HID_POLICY_REPORT_MS + s->delay_ms;
}

hid_policy_verdict_t hid_policy_check(const hid_script_t *s)
{
    if (hid_policy_check_size(s->bytes) != HID_POLICY_OK) {
        return HID_POLICY_SIZE;
    }
    if (s->err != HID_PARSE_OK) {
        return HID_POLICY_INVALID;
    }
    /* NOTE: a step array of HID_POLICY_MAX_LINES entries can only overflow past that many lines,
     * so an overflow is refused as "lines" too. */
    if (s->lines > HID_POLICY_MAX_LINES || s->overflow) {
        return HID_POLICY_LINES;
    }
    if (s->keys > HID_POLICY_MAX_KEYS) {
        return HID_POLICY_KEYS;
    }
    if (s->max_delay_ms > HID_POLICY_MAX_DELAY_MS) {
        return HID_POLICY_DELAY;
    }
    if (hid_policy_estimate_ms(s) > HID_POLICY_MAX_RUN_MS) {
        return HID_POLICY_DURATION;
    }
    return HID_POLICY_OK;
}

const char *hid_policy_str(hid_policy_verdict_t v)
{
    switch (v) {
        case HID_POLICY_OK:
            return "ok";
        case HID_POLICY_SIZE:
            return "size";
        case HID_POLICY_LINES:
            return "lines";
        case HID_POLICY_KEYS:
            return "keystrokes";
        case HID_POLICY_DELAY:
            return "delay";
        case HID_POLICY_DURATION:
            return "duration";
        case HID_POLICY_INVALID:
            return "invalid";
        default:
            return "?";
    }
}
