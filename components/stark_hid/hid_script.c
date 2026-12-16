/*
 * hid_script.c — the `stark-hid v1` parser (TASKS.md STARK-1202, ADR-0036 §5). See hid_script.h.
 */
#include "hid_script.h"

#include <string.h>

#include "hid_keymap.h"

#define USAGE_ENTER 0x28u
#define USAGE_TAB   0x2Bu
#define TOO_BIG     65535u

typedef struct {
    const char *buf;
    hid_step_t *steps;
    size_t cap;
    hid_script_t *out;
} parser_t;

static bool printable(char c)
{
    return (unsigned char)c >= 0x20u && (unsigned char)c <= 0x7Eu;
}

/* The line [p, p + n) is exactly `word`, or `word` followed by one space and more. */
static bool starts_with(const char *p, size_t n, const char *word, size_t *rest)
{
    size_t w = strlen(word);
    if (n < w || memcmp(p, word, w) != 0) {
        return false;
    }
    if (n == w) {
        *rest = w;
        return true;
    }
    if (p[w] != ' ') {
        return false;
    }
    *rest = w + 1u;
    return true;
}

static void add(parser_t *ps, const hid_step_t *step)
{
    if (ps->out->n < ps->cap) {
        ps->steps[ps->out->n] = *step;
        ps->out->n++;
    } else {
        ps->out->overflow = true;
    }
}

static hid_parse_err_t parse_text(parser_t *ps, size_t off, size_t n, uint16_t line)
{
    if (n == 0u) {
        return HID_PARSE_ARGS;
    }
    for (size_t i = 0u; i < n; i++) {
        if (!printable(ps->buf[off + i])) {
            return HID_PARSE_BYTE;
        }
    }
    hid_step_t s = {HID_STEP_TEXT, 0u, 0u, line, (uint16_t)off, (uint16_t)n, 0u};
    add(ps, &s);
    ps->out->keys += (uint32_t)n;
    return HID_PARSE_OK;
}

static hid_parse_err_t parse_combo(parser_t *ps, const char *p, size_t n, uint16_t line)
{
    if (n == 0u) {
        return HID_PARSE_ARGS;
    }
    uint8_t mods = 0u;
    uint8_t key = 0u;
    size_t start = 0u;
    for (size_t i = 0u; i <= n; i++) {
        if (i < n && p[i] != '+') {
            continue;
        }
        uint8_t usage = 0u;
        uint8_t mod = 0u;
        if (key != 0u || !hid_keymap_name(p + start, i - start, &usage, &mod)) {
            return HID_PARSE_COMBO; /* empty or unknown name, or anything after the key */
        }
        if (mod != 0u) {
            if ((mods & mod) != 0u) {
                return HID_PARSE_COMBO; /* the same modifier twice */
            }
            mods |= mod;
        } else {
            key = usage;
        }
        start = i + 1u;
    }
    hid_step_t s = {HID_STEP_KEY, mods, key, line, 0u, 0u, 0u};
    add(ps, &s);
    ps->out->keys++;
    return HID_PARSE_OK;
}

static hid_parse_err_t parse_delay(parser_t *ps, const char *p, size_t n, uint16_t line)
{
    if (n == 0u) {
        return HID_PARSE_ARGS;
    }
    if (n > 5u || p[0] == '0') {
        return HID_PARSE_DELAY;
    }
    uint32_t ms = 0u;
    for (size_t i = 0u; i < n; i++) {
        if (p[i] < '0' || p[i] > '9') {
            return HID_PARSE_DELAY;
        }
        ms = ms * 10u + (uint32_t)(p[i] - '0');
    }
    if (ms > 65535u) {
        return HID_PARSE_DELAY;
    }
    hid_step_t s = {HID_STEP_DELAY, 0u, 0u, line, 0u, 0u, (uint16_t)ms};
    add(ps, &s);
    ps->out->delay_ms += ms;
    if (ms > ps->out->max_delay_ms) {
        ps->out->max_delay_ms = ms;
    }
    return HID_PARSE_OK;
}

static hid_parse_err_t parse_bare_key(parser_t *ps, bool exact, uint8_t usage, uint16_t line)
{
    if (!exact) {
        return HID_PARSE_ARGS; /* anything after the command, a trailing space included */
    }
    hid_step_t s = {HID_STEP_KEY, 0u, usage, line, 0u, 0u, 0u};
    add(ps, &s);
    ps->out->keys++;
    return HID_PARSE_OK;
}

static bool blank(const char *p, size_t n)
{
    for (size_t i = 0u; i < n; i++) {
        if (p[i] != ' ' && p[i] != '\t') {
            return false;
        }
    }
    return true;
}

static hid_parse_err_t parse_line(parser_t *ps, size_t off, size_t n, uint16_t line)
{
    const char *p = ps->buf + off;
    if (line == 1u) {
        size_t h = strlen(HID_SCRIPT_HEADER);
        return (n == h && memcmp(p, HID_SCRIPT_HEADER, h) == 0) ? HID_PARSE_OK : HID_PARSE_HEADER;
    }
    if (n > HID_SCRIPT_LINE_MAX) {
        return HID_PARSE_LONG_LINE;
    }
    if (blank(p, n) || p[0] == '#') {
        return HID_PARSE_OK;
    }
    size_t rest = 0u;
    if (starts_with(p, n, "TEXT", &rest)) { /* the rest of the line, spaces kept */
        return parse_text(ps, off + rest, n - rest, line);
    }
    for (size_t i = 0u; i < n; i++) {
        if (!printable(p[i])) {
            return HID_PARSE_BYTE;
        }
    }
    if (starts_with(p, n, "KEY", &rest)) {
        return parse_combo(ps, p + rest, n - rest, line);
    }
    if (starts_with(p, n, "DELAY", &rest)) {
        return parse_delay(ps, p + rest, n - rest, line);
    }
    if (starts_with(p, n, "ENTER", &rest)) {
        return parse_bare_key(ps, n == strlen("ENTER"), USAGE_ENTER, line);
    }
    if (starts_with(p, n, "TAB", &rest)) {
        return parse_bare_key(ps, n == strlen("TAB"), USAGE_TAB, line);
    }
    return HID_PARSE_UNKNOWN;
}

hid_parse_err_t hid_script_parse(const char *buf, size_t len, hid_step_t *steps, size_t cap,
                                 hid_script_t *out)
{
    memset(out, 0, sizeof *out);
    out->bytes = (uint32_t)(len > UINT32_MAX ? UINT32_MAX : len);
    if (len > TOO_BIG) {
        out->err = HID_PARSE_TOO_BIG;
        return out->err;
    }
    parser_t ps = {buf, steps, cap, out};
    size_t start = 0u;
    uint16_t line = 0u;
    while (start < len || line == 0u) {
        size_t end = start;
        while (end < len && buf[end] != '\n') {
            end++;
        }
        line++;
        size_t n = end - start;
        if (n > 0u && buf[start + n - 1u] == '\r') {
            n--;
        }
        hid_parse_err_t err = parse_line(&ps, start, n, line);
        if (err != HID_PARSE_OK) {
            out->err = err;
            out->err_line = line;
            out->lines = line;
            return err;
        }
        start = end + 1u;
    }
    out->lines = line;
    return HID_PARSE_OK;
}

const char *hid_parse_err_str(hid_parse_err_t err)
{
    switch (err) {
        case HID_PARSE_OK:
            return "ok";
        case HID_PARSE_HEADER:
            return "header";
        case HID_PARSE_UNKNOWN:
            return "unknown command";
        case HID_PARSE_ARGS:
            return "argument";
        case HID_PARSE_BYTE:
            return "byte";
        case HID_PARSE_COMBO:
            return "key combination";
        case HID_PARSE_DELAY:
            return "delay";
        case HID_PARSE_LONG_LINE:
            return "line too long";
        case HID_PARSE_TOO_BIG:
            return "too big";
        default:
            return "?";
    }
}
