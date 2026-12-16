/*
 * hid_session.c — the USB-HID session (TASKS.md STARK-1205, ADR-0036). See hid_session.h.
 */
#include "hid_session.h"

#include <string.h>

#include "hid_keymap.h"

#define FNV_PRIME   16777619u
#define USAGE_ENTER 0x28u
#define USAGE_TAB   0x2Bu

static uint32_t fnv(uint32_t h, uint8_t b)
{
    return (h ^ b) * FNV_PRIME;
}

uint32_t hid_stream_add(uint32_t h, uint8_t mods, uint8_t usage)
{
    char c = '\0';
    if (hid_keymap_char(mods, usage, &c)) {
        return fnv(h, (uint8_t)c);
    }
    if (mods == 0u && usage == USAGE_ENTER) {
        return fnv(h, (uint8_t)'\n');
    }
    if (mods == 0u && usage == USAGE_TAB) {
        return fnv(h, (uint8_t)'\t');
    }
    return fnv(fnv(fnv(h, 0x01u), mods), usage);
}

uint32_t hid_stream_hash(const char *buf, const hid_step_t *steps, size_t n)
{
    uint32_t h = HID_HASH_OFFSET;
    for (size_t i = 0u; i < n; i++) {
        const hid_step_t *st = &steps[i];
        if (st->kind == HID_STEP_KEY) {
            h = hid_stream_add(h, st->mods, st->usage);
        } else if (st->kind == HID_STEP_TEXT) {
            for (uint16_t k = 0u; k < st->len; k++) {
                hid_key_t key = {0u, false};
                (void)hid_keymap_ascii(buf[st->off + k], &key);
                h = hid_stream_add(h, key.shift ? HID_MOD_SHIFT : 0u, key.usage);
            }
        }
    }
    return h;
}

void hid_session_init(hid_session_t *s, const hid_port_t *port, hid_step_t *steps, size_t cap)
{
    memset(s, 0, sizeof *s);
    s->port = *port;
    s->steps = steps;
    s->cap = cap;
    s->verdict = HID_POLICY_INVALID;
}

stark_err_t hid_session_load(hid_session_t *s, const char *buf, size_t len)
{
    if (s->state != HID_SES_IDLE) {
        return STARK_ERR_STATE;
    }
    s->loaded = false;
    s->confirmed = false;
    s->buf = buf;
    if (hid_policy_check_size(len) != HID_POLICY_OK) {
        memset(&s->script, 0, sizeof s->script);
        s->script.bytes = (uint32_t)(len > UINT32_MAX ? UINT32_MAX : len);
        s->verdict = HID_POLICY_SIZE;
        return STARK_OK;
    }
    (void)hid_script_parse(buf, len, s->steps, s->cap, &s->script);
    s->verdict = hid_policy_check(&s->script);
    s->loaded = (s->verdict == HID_POLICY_OK);
    s->hash = s->loaded ? hid_stream_hash(buf, s->steps, s->script.n) : 0u;
    return STARK_OK;
}

stark_err_t hid_session_arm(hid_session_t *s)
{
    if (s->state != HID_SES_IDLE || !s->loaded) {
        return STARK_ERR_STATE;
    }
    stark_err_t err = s->port.install(s->port.ctx);
    if (err != STARK_OK) {
        return err;
    }
    s->state = HID_SES_ARMED;
    s->confirmed = false;
    return STARK_OK;
}

stark_err_t hid_session_confirm(hid_session_t *s)
{
    if (s->state != HID_SES_READY) {
        return STARK_ERR_STATE;
    }
    s->confirmed = true;
    return STARK_OK;
}

static bool sink(void *ctx, const uint8_t report[HID_REPORT_BYTES])
{
    hid_session_t *s = ctx;
    return s->port.send(s->port.ctx, report);
}

stark_err_t hid_session_start(hid_session_t *s, uint32_t now_ms)
{
    if (s->state != HID_SES_READY || !s->confirmed) {
        return STARK_ERR_STATE;
    }
    s->confirmed = false; /* one run per confirmation */
    if (!hid_run_start(&s->run, s->buf, &s->script, s->steps, sink, s, now_ms)) {
        return STARK_ERR_STATE;
    }
    s->state = HID_SES_RUNNING;
    s->started_ms = now_ms;
    s->pending = HID_END_NONE;
    s->port.busy(s->port.ctx, true);
    return STARK_OK;
}

static void stop(hid_session_t *s, uint32_t now_ms)
{
    hid_end_t end = HID_END_DONE;
    if (s->run.state != HID_RUN_DONE) {
        end = s->pending;
        if (end == HID_END_NONE) {
            /* The send failed before a tick saw the host change: ask it now, so a suspend is
             * not reported as an unplug. */
            end = (s->port.host(s->port.ctx) == HID_HOST_SUSPENDED) ? HID_END_SUSPEND
                                                                    : HID_END_UNPLUG;
        }
    }
    s->outcome.end = end;
    s->outcome.keys = s->run.keys;
    s->outcome.ms = now_ms - s->started_ms;
    s->outcome.line = s->run.line;
    s->has_outcome = true;
    s->port.busy(s->port.ctx, false);
    s->port.uninstall(s->port.ctx);
    s->state = HID_SES_IDLE;
}

static void end_run(hid_session_t *s, hid_end_t why, uint32_t now_ms)
{
    if (s->pending == HID_END_NONE) {
        s->pending = why;
    }
    hid_run_abort(&s->run, now_ms);
}

void hid_session_abort(hid_session_t *s, uint32_t now_ms)
{
    if (s->state == HID_SES_RUNNING) {
        end_run(s, HID_END_KEY, now_ms);
        if (s->run.state != HID_RUN_RUNNING) {
            stop(s, now_ms);
        }
    }
}

hid_ses_state_t hid_session_tick(hid_session_t *s, uint32_t now_ms)
{
    if (s->state == HID_SES_IDLE) {
        return s->state;
    }
    hid_host_t host = s->port.host(s->port.ctx);
    if (s->state != HID_SES_RUNNING) {
        s->state = (host == HID_HOST_MOUNTED) ? HID_SES_READY : HID_SES_ARMED;
        if (s->state == HID_SES_ARMED) {
            s->confirmed = false; /* a confirmation is for the host that was there */
        }
        return s->state;
    }
    if (host == HID_HOST_SUSPENDED) {
        end_run(s, HID_END_SUSPEND, now_ms);
    } else if (host == HID_HOST_NONE) {
        end_run(s, HID_END_UNPLUG, now_ms);
    }
    if (hid_run_poll(&s->run, now_ms) != HID_RUN_RUNNING) {
        stop(s, now_ms);
    }
    return s->state;
}

void hid_session_disarm(hid_session_t *s, uint32_t now_ms)
{
    if (s->state == HID_SES_RUNNING) {
        end_run(s, HID_END_DISARM, now_ms);
        /* The release is paced: give it its period, then stop whatever the runner says. */
        uint32_t t = now_ms;
        for (unsigned i = 0u; i <= HID_POLICY_REPORT_MS && s->run.state == HID_RUN_RUNNING; i++) {
            (void)hid_run_poll(&s->run, t);
            t = s->run.next_ms;
        }
        stop(s, t);
        return;
    }
    if (s->state != HID_SES_IDLE) {
        s->port.uninstall(s->port.ctx);
        s->state = HID_SES_IDLE;
    }
    s->confirmed = false;
}

uint32_t hid_session_wait_ms(const hid_session_t *s, uint32_t now_ms)
{
    return (s->state == HID_SES_RUNNING) ? hid_run_wait_ms(&s->run, now_ms) : 0u;
}

bool hid_session_take_outcome(hid_session_t *s, hid_outcome_t *out)
{
    if (!s->has_outcome) {
        return false;
    }
    *out = s->outcome;
    s->has_outcome = false;
    return true;
}

const char *hid_end_str(hid_end_t end)
{
    switch (end) {
        case HID_END_NONE:
            return "none";
        case HID_END_DONE:
            return "done";
        case HID_END_KEY:
            return "key";
        case HID_END_UNPLUG:
            return "unplug";
        case HID_END_SUSPEND:
            return "suspend";
        case HID_END_DISARM:
            return "disarm";
        default:
            return "?";
    }
}

const char *hid_ses_state_str(hid_ses_state_t st)
{
    switch (st) {
        case HID_SES_IDLE:
            return "idle";
        case HID_SES_ARMED:
            return "armed";
        case HID_SES_READY:
            return "ready";
        case HID_SES_RUNNING:
            return "running";
        default:
            return "?";
    }
}
