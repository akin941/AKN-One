/*
 * hid_run.c — the USB-HID runner (TASKS.md STARK-1203, ADR-0036 §4). See hid_run.h.
 */
#include "hid_run.h"

#include <string.h>

#include "hid_keymap.h"
#include "hid_policy.h"

/* a is at or after b, across the clock's wrap. */
static bool due(uint32_t now, uint32_t at)
{
    return (int32_t)(now - at) >= 0;
}

bool hid_run_start(hid_run_t *r, const char *buf, const hid_script_t *s, const hid_step_t *steps,
                   hid_sink_fn sink, void *ctx, uint32_t now_ms)
{
    memset(r, 0, sizeof *r);
    if (buf == NULL || s == NULL || sink == NULL || (steps == NULL && s->n != 0u) ||
        hid_policy_check(s) != HID_POLICY_OK) {
        return false;
    }
    r->buf = buf;
    r->steps = steps;
    r->n = s->n;
    r->sink = sink;
    r->ctx = ctx;
    r->state = HID_RUN_RUNNING;
    r->next_ms = now_ms;
    r->line = (s->n > 0u) ? steps[0].line : 0u;
    return true;
}

static void release_and_stop(hid_run_t *r, hid_run_state_t st)
{
    uint8_t rep[HID_REPORT_BYTES];
    hid_report_release(rep);
    (void)r->sink(r->ctx, rep);
    r->pressed = false;
    r->state = st;
}

static void send(hid_run_t *r, uint8_t mods, uint8_t usage, uint32_t now_ms)
{
    uint8_t rep[HID_REPORT_BYTES];
    hid_report_press(mods, usage, rep);
    if (!r->sink(r->ctx, rep)) {
        release_and_stop(r, HID_RUN_FAILED);
        return;
    }
    r->next_ms = now_ms + HID_POLICY_REPORT_MS;
}

/* The key the current step presses next (TEXT: its character; KEY: the combination). */
static void current_key(const hid_run_t *r, uint8_t *mods, uint8_t *usage)
{
    const hid_step_t *st = &r->steps[r->step];
    if (st->kind == HID_STEP_KEY) {
        *mods = st->mods;
        *usage = st->usage;
        return;
    }
    hid_key_t k = {0u, false};
    (void)hid_keymap_ascii(r->buf[st->off + r->pos], &k); /* the parser admitted printable only */
    *mods = k.shift ? HID_MOD_SHIFT : 0u;
    *usage = k.usage;
}

/* After a key's release: the next character of the TEXT, or the next step. */
static void advance(hid_run_t *r)
{
    const hid_step_t *st = &r->steps[r->step];
    if (st->kind == HID_STEP_TEXT && (uint16_t)(r->pos + 1u) < st->len) {
        r->pos++;
        return;
    }
    r->step++;
    r->pos = 0u;
    if (r->step < r->n) {
        r->line = r->steps[r->step].line;
    }
}

hid_run_state_t hid_run_poll(hid_run_t *r, uint32_t now_ms)
{
    if (r->state != HID_RUN_RUNNING || !due(now_ms, r->next_ms)) {
        return r->state;
    }
    if (r->aborting) {
        release_and_stop(r, HID_RUN_ABORTED);
        return r->state;
    }
    if (r->pressed) {
        uint8_t rep[HID_REPORT_BYTES];
        hid_report_release(rep);
        if (!r->sink(r->ctx, rep)) {
            release_and_stop(r, HID_RUN_FAILED);
            return r->state;
        }
        r->pressed = false;
        r->next_ms = now_ms + HID_POLICY_REPORT_MS;
        advance(r);
        if (r->step >= r->n) {
            r->state = HID_RUN_DONE;
        }
        return r->state;
    }
    if (r->step >= r->n) {
        r->state = HID_RUN_DONE;
        return r->state;
    }
    const hid_step_t *st = &r->steps[r->step];
    if (st->kind == HID_STEP_DELAY) {
        r->next_ms = now_ms + st->ms; /* a final DELAY is waited out before "done" */
        advance(r);
        return r->state;
    }
    uint8_t mods = 0u;
    uint8_t usage = 0u;
    current_key(r, &mods, &usage);
    send(r, mods, usage, now_ms);
    if (r->state == HID_RUN_RUNNING) {
        r->pressed = true;
        r->keys++;
    }
    return r->state;
}

uint32_t hid_run_wait_ms(const hid_run_t *r, uint32_t now_ms)
{
    if (r->state != HID_RUN_RUNNING || due(now_ms, r->next_ms)) {
        return 0u;
    }
    return r->next_ms - now_ms;
}

void hid_run_abort(hid_run_t *r, uint32_t now_ms)
{
    if (r->state != HID_RUN_RUNNING) {
        return;
    }
    r->aborting = true;
    /* NOTE: a DELAY in progress is cut short: the release waits only for the report period. */
    uint32_t period_end = r->next_ms;
    if (!r->pressed && r->pos == 0u && r->step > 0u &&
        r->steps[r->step - 1u].kind == HID_STEP_DELAY) {
        period_end = now_ms;
    }
    r->next_ms = period_end;
    (void)hid_run_poll(r, now_ms);
}

const char *hid_run_state_str(hid_run_state_t st)
{
    switch (st) {
        case HID_RUN_IDLE:
            return "idle";
        case HID_RUN_RUNNING:
            return "running";
        case HID_RUN_DONE:
            return "done";
        case HID_RUN_ABORTED:
            return "aborted";
        case HID_RUN_FAILED:
            return "failed";
        default:
            return "?";
    }
}
