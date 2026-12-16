#!/usr/bin/env python3
"""
gen_hid_vectors.py — USB-HID keyboard, script and run vectors (TASKS.md STARK-1201 … 1203,
ADR-0036 §4-5) written as test/fake/fake_hid_vectors.h.

SPEC-DERIVED. The rows below are transcribed from the USB HID Usage Tables, keyboard/keypad page
0x07: each usage with the US legend printed on its key (unshifted, shifted). The firmware's table
in components/stark_hid/hid_keymap.c is a lookup by character; this reference is built the other
way round, from the usage rows, so a transcription slip in either one shows up as a mismatch.
The boot-keyboard report layout (modifier byte, reserved byte, six key slots) and the modifier
bits (left Ctrl, Shift, Alt, GUI = bits 0-3) are from the HID specification's appendix B.

The `stark-hid v1` scripts are parsed here by an independent, regular-expression reference of
ADR-0036 §5's grammar (the firmware scans bytes), and checked against the §4 limits.

Usage:
  gen_hid_vectors.py            write test/fake/fake_hid_vectors.h
  gen_hid_vectors.py --check    exit 1 if the committed file differs (CI lint)
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "test/fake/fake_hid_vectors.h"

# (usage, unshifted legend, shifted legend), keyboard page 0x07, US layout.
LETTERS = [(0x04 + i, chr(ord("a") + i), chr(ord("A") + i)) for i in range(26)]
DIGITS = [(0x1E, "1", "!"), (0x1F, "2", "@"), (0x20, "3", "#"), (0x21, "4", "$"),
          (0x22, "5", "%"), (0x23, "6", "^"), (0x24, "7", "&"), (0x25, "8", "*"),
          (0x26, "9", "("), (0x27, "0", ")")]
PUNCT = [(0x2C, " ", None), (0x2D, "-", "_"), (0x2E, "=", "+"), (0x2F, "[", "{"),
         (0x30, "]", "}"), (0x31, "\\", "|"), (0x33, ";", ":"), (0x34, "'", '"'),
         (0x35, "`", "~"), (0x36, ",", "<"), (0x37, ".", ">"), (0x38, "/", "?")]
ROWS = LETTERS + DIGITS + PUNCT

# Named keys (ADR-0036 §5, STARK-1201): the usage of each.
NAMED = [("ENTER", 0x28), ("ESC", 0x29), ("BACKSPACE", 0x2A), ("TAB", 0x2B), ("SPACE", 0x2C),
         ("INSERT", 0x49), ("HOME", 0x4A), ("PGUP", 0x4B), ("DELETE", 0x4C), ("END", 0x4D),
         ("PGDN", 0x4E), ("RIGHT", 0x4F), ("LEFT", 0x50), ("DOWN", 0x51), ("UP", 0x52)]
NAMED += [("F%d" % (i + 1), 0x3A + i) for i in range(12)]
# Single letters and digits name their key without a shift (KEY CTRL+C).
NAMED += [(chr(ord("A") + i), 0x04 + i) for i in range(26)]
NAMED += [(str((i + 1) % 10), 0x1E + i) for i in range(10)]
MODS = [("CTRL", 0x01), ("SHIFT", 0x02), ("ALT", 0x04), ("GUI", 0x08)]
SHIFT_BIT = 0x02


def ascii_table():
    """For each printable character 0x20-0x7E: (usage, shift)."""
    by_char = {}
    for usage, plain, shifted in ROWS:
        for ch, sh in ((plain, False), (shifted, True)):
            if ch is None:
                continue
            assert ch not in by_char, "two keys print %r" % ch
            by_char[ch] = (usage, sh)
    table = []
    for code in range(0x20, 0x7F):
        assert chr(code) in by_char, "no key prints %r" % chr(code)
        table.append(by_char[chr(code)])
    assert len(by_char) == 95
    return table


def report(mods, usage):
    return [mods, 0, usage, 0, 0, 0, 0, 0]


def reports():
    """A plain key, every shifted ASCII key, every modifier alone and with a key, and combinations
    of two to four modifiers with a key."""
    out = []
    table = ascii_table()
    for ch in ("a", "z", "0", " ", "/", "A", "~", "\"", "?"):
        usage, sh = table[ord(ch) - 0x20]
        out.append(("ascii '%s'" % ("\\\\" if ch == "\\" else ch.replace('"', '\\"')),
                    SHIFT_BIT if sh else 0, usage))
    for name, bit in MODS:
        out.append((name, bit, 0))
        out.append((name + "+T", bit, 0x17))
    combos = [("CTRL+ALT+T", 0x05, 0x17), ("CTRL+SHIFT+ESC", 0x03, 0x29),
              ("GUI+R", 0x08, 0x15), ("CTRL+SHIFT+ALT+GUI+F12", 0x0F, 0x45),
              ("ALT+F4", 0x04, 0x3D), ("CTRL+ALT+DELETE", 0x05, 0x4C)]
    out += combos
    return [(n, m, u, report(m, u)) for n, m, u in out]


# --- stark-hid v1 (STARK-1202) ------------------------------------------------------------
HEADER = "# stark-hid v1"
LINE_MAX = 255
MAX_BYTES, MAX_LINES, MAX_KEYS, MAX_DELAY, MAX_RUN, REPORT_MS = 4096, 256, 2048, 10000, 120000, 10
ERRS = ["OK", "HEADER", "UNKNOWN", "ARGS", "BYTE", "COMBO", "DELAY", "LONG_LINE", "TOO_BIG"]
VERDICTS = ["OK", "SIZE", "LINES", "KEYS", "DELAY", "DURATION", "INVALID"]
PRINTABLE = re.compile(r"^[\x20-\x7e]*$")
NAME_USAGE = {n: u for n, u in NAMED}
MOD_BIT = dict(MODS)


def parse_combo(arg):
    mods, key = 0, None
    for tok in arg.split("+"):
        if key is not None:
            return None
        t = tok.upper()
        if t in MOD_BIT:
            if mods & MOD_BIT[t]:
                return None
            mods |= MOD_BIT[t]
        elif t in NAME_USAGE and (len(tok) > 1 or tok.isalnum()):
            key = NAME_USAGE[t]
        else:
            return None
    return mods, key or 0


def parse(text):
    """-> (err, err_line, steps, lines, keys, delay_ms, max_delay). Steps are tuples
    ("T", line, text) / ("K", line, mods, usage) / ("D", line, ms)."""
    data = text.encode("latin-1")
    lines = data.split(b"\n")
    if data.endswith(b"\n"):
        lines = lines[:-1]
    if not lines:
        lines = [b""]
    steps, keys, delay, maxd = [], 0, 0, 0
    for i, raw in enumerate(lines, 1):
        line = raw[:-1] if raw.endswith(b"\r") else raw
        s = line.decode("latin-1")
        fail = lambda e: (e, i, steps, i, keys, delay, maxd)
        if i == 1:
            if s != HEADER:
                return fail("HEADER")
            continue
        if len(line) > LINE_MAX:
            return fail("LONG_LINE")
        if re.fullmatch(r"[ \t]*", s) or s.startswith("#"):
            continue
        m = re.fullmatch(r"TEXT(?: (.*))?", s, re.S)
        if m:
            body = m.group(1) or ""
            if body == "":
                return fail("ARGS")
            if not PRINTABLE.match(body):
                return fail("BYTE")
            steps.append(("T", i, body))
            keys += len(body)
            continue
        if not PRINTABLE.match(s):
            return fail("BYTE")
        m = re.fullmatch(r"(KEY|DELAY|ENTER|TAB)(?: (.*))?", s)
        if not m:
            return fail("UNKNOWN")
        cmd, arg = m.group(1), m.group(2)
        if cmd in ("ENTER", "TAB"):
            if arg is not None:
                return fail("ARGS")
            steps.append(("K", i, 0, NAME_USAGE[cmd]))
            keys += 1
        elif not arg:
            return fail("ARGS")
        elif cmd == "KEY":
            c = parse_combo(arg)
            if c is None:
                return fail("COMBO")
            steps.append(("K", i, c[0], c[1]))
            keys += 1
        else:
            if not re.fullmatch(r"[1-9][0-9]{0,4}", arg) or int(arg) > 65535:
                return fail("DELAY")
            steps.append(("D", i, int(arg)))
            delay += int(arg)
            maxd = max(maxd, int(arg))
    return ("OK", 0, steps, len(lines), keys, delay, maxd)


def verdict(text, parsed):
    err, _, _, lines, keys, delay, maxd = parsed
    if len(text.encode("latin-1")) > MAX_BYTES:
        return "SIZE"
    if err != "OK":
        return "INVALID"
    if lines > MAX_LINES:
        return "LINES"
    if keys > MAX_KEYS:
        return "KEYS"
    if maxd > MAX_DELAY:
        return "DELAY"
    if keys * 2 * REPORT_MS + delay > MAX_RUN:
        return "DURATION"
    return "OK"


H = HEADER + "\n"
SCRIPTS = [
    ("hello", H + "TEXT Hello, world!\nENTER\n"),
    ("crlf", "# stark-hid v1\r\nTEXT a b\r\nTAB\r\n"),
    ("no final newline", H + "TEXT x"),
    ("comments and blanks", H + "# a comment\n\n   \n\t\nTEXT  two spaces kept \n"),
    ("every command", H + "KEY GUI+R\nDELAY 500\nTEXT notepad\nENTER\nDELAY 1\n"
     "KEY ctrl+shift+Esc\nTAB\nKEY ALT+F4\nKEY GUI\nKEY f12\nKEY a\n"),
    ("all printable", H + "TEXT " + "".join(chr(c) for c in range(0x20, 0x7F)) + "\n"),
    ("header only", H),
    ("empty", ""),
    ("wrong header", "# stark-hid v2\nTEXT a\n"),
    ("header trailing space", "# stark-hid v1 \nTEXT a\n"),
    ("no header", "TEXT a\n"),
    ("lower-case command", H + "text a\n"),
    ("REPEAT", H + "TEXT a\nREPEAT 3\n"),
    ("LOOP", H + "LOOP\n"),
    ("WHILE", H + "WHILE 1\n"),
    ("INCLUDE", H + "INCLUDE other.txt\n"),
    ("GOTO", H + "GOTO 2\n"),
    ("STRING (another language)", H + "STRING a\n"),
    ("TEXT without text", H + "TEXT\n"),
    ("TEXT with one space", H + "TEXT \n"),
    ("TEXTX", H + "TEXTX\n"),
    ("tab in TEXT", H + "TEXT a\tb\n"),
    ("non-ASCII in TEXT", H + "TEXT caf\xe9\n"),
    ("DEL in TEXT", H + "TEXT a\x7f\n"),
    ("control byte in a command", H + "ENTER\x01\n"),
    ("ENTER with an argument", H + "ENTER 2\n"),
    ("ENTER trailing space", H + "ENTER \n"),
    ("KEY without a combo", H + "KEY\n"),
    ("KEY two keys", H + "KEY A+B\n"),
    ("KEY modifier twice", H + "KEY CTRL+ctrl+T\n"),
    ("KEY empty name", H + "KEY CTRL++T\n"),
    ("KEY unknown name", H + "KEY CTRL+F13\n"),
    ("KEY spaces", H + "KEY CTRL + T\n"),
    ("KEY punctuation", H + "KEY CTRL+/\n"),
    ("DELAY without a number", H + "DELAY\n"),
    ("DELAY 0", H + "DELAY 0\n"),
    ("DELAY leading zero", H + "DELAY 0100\n"),
    ("DELAY sign", H + "DELAY -5\n"),
    ("DELAY 65536", H + "DELAY 65536\n"),
    ("DELAY 65535", H + "DELAY 65535\n"),
    ("DELAY 10000", H + "DELAY 10000\n"),
    ("DELAY 10001", H + "DELAY 10001\n"),
    ("long line", H + "TEXT " + "x" * 251 + "\n"),
    ("line 255", H + "TEXT " + "x" * 250 + "\n"),
    ("long comment", H + "#" + "c" * 255 + "\n"),
    ("error line counted", H + "TEXT a\n\nTEXT b\nBAD\nTEXT c\n"),
]
MAX_STEPS = 16


def cstr(text):
    out = []
    for ch in text.encode("latin-1"):
        if ch == 0x22 or ch == 0x5C:
            out.append("\\" + chr(ch))
        elif 0x20 <= ch <= 0x7E and ch != 0x3F:
            out.append(chr(ch))
        else:
            out.append("\\%03o" % ch)
    return '"' + "".join(out) + '"'


def render_scripts():
    out = [
        "typedef struct {",
        "    char kind; /* 'T', 'K', 'D' */",
        "    uint16_t line;",
        "    uint8_t mods;",
        "    uint8_t usage;",
        "    uint16_t ms;",
        "    const char *text;",
        "} fake_hid_step_vec_t;",
        "",
        "typedef struct {",
        "    const char *name;",
        "    const char *script;",
        "    uint16_t script_len;",
        "    uint8_t err;     /* hid_parse_err_t */",
        "    uint16_t err_line;",
        "    uint32_t lines;",
        "    uint32_t keys;",
        "    uint32_t delay_ms;",
        "    uint32_t max_delay_ms;",
        "    uint32_t estimate_ms;",
        "    uint8_t verdict; /* hid_policy_verdict_t */",
        "    uint8_t n;",
        "    fake_hid_step_vec_t steps[%d];" % MAX_STEPS,
        "} fake_hid_script_vec_t;",
        "",
        "static const fake_hid_script_vec_t k_hid_scripts[] = {",
    ]
    for name, text in SCRIPTS:
        p = parse(text)
        err, eline, steps, lines, keys, delay, maxd = p
        assert len(steps) <= MAX_STEPS
        est = keys * 2 * REPORT_MS + delay
        ss = []
        for st in steps:
            if st[0] == "T":
                ss.append("{'T', %d, 0, 0, 0, %s}" % (st[1], cstr(st[2])))
            elif st[0] == "K":
                ss.append("{'K', %d, 0x%02X, 0x%02X, 0, NULL}" % (st[1], st[2], st[3]))
            else:
                ss.append("{'D', %d, 0, 0, %d, NULL}" % (st[1], st[2]))
        out.append("    {%s, %s, %d, %d, %d, %u, %u, %u, %u, %u, %d, %d, {%s}}," % (
            cstr(name), cstr(text), len(text.encode("latin-1")), ERRS.index(err), eline, lines,
            keys, delay, maxd, est, VERDICTS.index(verdict(text, p)), len(steps),
            ", ".join(ss) if ss else "{0}"))
    out.append("};")
    out.append("#define FAKE_HID_SCRIPTS (sizeof k_hid_scripts / sizeof k_hid_scripts[0])")
    out.append("")
    return out


# --- the runner's report sequence (STARK-1203) --------------------------------------------
RUN_SCRIPTS = ["hello", "every command", "crlf", "header only"]
MAX_REPORTS = 40


def simulate(steps):
    """Reports as (t_ms, mods, usage) when the runner is polled every millisecond from t = 0:
    each keystroke is a press then, one period later, a release (0, 0); a report waits for the
    period after the one before; a DELAY starts when it is reached and holds the next report for
    its length."""
    table = ascii_table()
    t, out = 0, []
    for st in steps:
        if st[0] == "D":
            t += st[2]
            continue
        keys = [(st[2], st[3])] if st[0] == "K" else [
            (SHIFT_BIT if table[ord(c) - 0x20][1] else 0, table[ord(c) - 0x20][0])
            for c in st[2]]
        for mods, usage in keys:
            out.append((t, mods, usage))
            out.append((t + REPORT_MS, 0, 0))
            t += 2 * REPORT_MS
    return out


def render_runs():
    by_name = dict(SCRIPTS)
    out = [
        "typedef struct {",
        "    uint32_t t_ms;",
        "    uint8_t mods;",
        "    uint8_t usage;",
        "} fake_hid_report_at_t;",
        "",
        "typedef struct {",
        "    const char *script_name; /* in k_hid_scripts */",
        "    uint8_t n;",
        "    fake_hid_report_at_t reports[%d];" % MAX_REPORTS,
        "} fake_hid_run_vec_t;",
        "",
        "static const fake_hid_run_vec_t k_hid_runs[] = {",
    ]
    for name in RUN_SCRIPTS:
        reps = simulate(parse(by_name[name])[2])
        assert len(reps) <= MAX_REPORTS
        body = ", ".join("{%d, 0x%02X, 0x%02X}" % r for r in reps) if reps else "{0}"
        out.append("    {%s, %d, {%s}}," % (cstr(name), len(reps), body))
    out.append("};")
    out.append("#define FAKE_HID_RUNS (sizeof k_hid_runs / sizeof k_hid_runs[0])")
    out.append("")
    return out


def render():
    table = ascii_table()
    out = [
        "/* Generated by scripts/gen_hid_vectors.py (STARK-1201, ADR-0036 §5) — do not edit.",
        " * SPEC-DERIVED: the USB HID Usage Tables' keyboard page (0x07), US legends, built",
        " * from the usage rows (the firmware looks up by character), the named keys, and",
        " * boot-keyboard reports (HID spec appendix B). Host tests only. */",
        "/* clang-format off */",
        "#pragma once",
        "",
        "#include <stdbool.h>",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "",
        "typedef struct {",
        "    uint8_t usage;",
        "    bool shift;",
        "} fake_hid_ascii_vec_t;",
        "",
        "/* Index = character - 0x20, for 0x20 .. 0x7E. */",
        "static const fake_hid_ascii_vec_t k_hid_ascii[95] = {",
    ]
    for i, (usage, sh) in enumerate(table):
        ch = chr(0x20 + i)
        shown = {"\\": "backslash", "/": "slash", "*": "star"}.get(ch, ch)
        out.append("    {0x%02X, %s}, /* %s */" % (usage, "true" if sh else "false", shown))
    out.append("};")
    out.append("")
    out.append("typedef struct {")
    out.append("    const char *name;")
    out.append("    uint8_t usage; /* 0 for a modifier */")
    out.append("    uint8_t mod;   /* 0 for a key */")
    out.append("} fake_hid_name_vec_t;")
    out.append("")
    out.append("static const fake_hid_name_vec_t k_hid_names[] = {")
    for name, usage in NAMED:
        out.append('    {"%s", 0x%02X, 0x00},' % (name, usage))
    for name, bit in MODS:
        out.append('    {"%s", 0x00, 0x%02X},' % (name, bit))
    out.append("};")
    out.append("#define FAKE_HID_NAMES (sizeof k_hid_names / sizeof k_hid_names[0])")
    out.append("")
    out.append("typedef struct {")
    out.append("    const char *what;")
    out.append("    uint8_t mods;")
    out.append("    uint8_t usage;")
    out.append("    uint8_t report[8];")
    out.append("} fake_hid_report_vec_t;")
    out.append("")
    out.append("static const fake_hid_report_vec_t k_hid_reports[] = {")
    for what, mods, usage, rep in reports():
        out.append('    {"%s", 0x%02X, 0x%02X, {%s}},' % (
            what, mods, usage, ", ".join("0x%02X" % b for b in rep)))
    out.append("};")
    out.append("#define FAKE_HID_REPORTS (sizeof k_hid_reports / sizeof k_hid_reports[0])")
    out.append("")
    out += render_scripts()
    out += render_runs()
    return "\n".join(out)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args(argv)
    text = render()
    if args.check:
        if not OUT.exists() or OUT.read_text() != text:
            print("STALE: %s — run scripts/gen_hid_vectors.py" % OUT, file=sys.stderr)
            return 1
        return 0
    OUT.write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
