"""starkcard — a `stark-hid v1` script (docs/hid-format.md). The firmware's grammar
(components/stark_hid/hid_script.c) and output policy (hid_policy.c), mirrored. A script is
invalid when it breaks the grammar (with its line) or any fixed limit.
"""
import re

from .errors import ParseError

HEADER = "# stark-hid v1"
LINE_MAX = 255
MAX_BYTES, MAX_LINES, MAX_KEYS, MAX_DELAY, MAX_RUN, REPORT_MS = 4096, 256, 2048, 10000, 120000, 10

_MODS = {"CTRL": 0x01, "SHIFT": 0x02, "ALT": 0x04, "GUI": 0x08}
# Named keys, case-insensitive (usage from the HID Usage Tables; 0 where only validity matters).
_NAMES = {"ENTER": 0x28, "ESC": 0x29, "BACKSPACE": 0x2A, "TAB": 0x2B, "SPACE": 0x2C,
          "INSERT": 0x49, "HOME": 0x4A, "PGUP": 0x4B, "DELETE": 0x4C, "END": 0x4D, "PGDN": 0x4E,
          "RIGHT": 0x4F, "LEFT": 0x50, "DOWN": 0x51, "UP": 0x52}
_NAMES.update({"F%d" % n: 0x39 + n for n in range(1, 13)})
_NAMES.update({chr(ord("A") + i): 0x04 + i for i in range(26)})
_NAMES.update({str((d + 1) % 10): 0x1E + d for d in range(10)})
_PRINTABLE = re.compile(r"\A[\x20-\x7e]*\Z")


def _combo(lineno, arg):
    mods, key = 0, None
    for tok in arg.split("+"):
        if key is not None:
            raise ParseError(lineno, "KEY: a key must be last (%r)" % arg)
        t = tok.upper()
        if t in _MODS:
            if mods & _MODS[t]:
                raise ParseError(lineno, "KEY: modifier twice (%r)" % arg)
            mods |= _MODS[t]
        elif t in _NAMES and (len(tok) > 1 or tok.isalnum()):
            key = _NAMES[t]
        else:
            raise ParseError(lineno, "KEY: unknown name %r" % tok)
    return mods, key or 0


def parse(text):
    data = text.encode("latin-1", "replace")
    if len(data) > MAX_BYTES:
        raise ParseError(0, "over the size limit (%d > %d bytes)" % (len(data), MAX_BYTES))
    raw_lines = data.split(b"\n")
    if data.endswith(b"\n"):
        raw_lines = raw_lines[:-1]
    if not raw_lines:
        raw_lines = [b""]
    steps, keys, delay, maxd = [], 0, 0, 0
    for i, raw in enumerate(raw_lines, 1):
        line = raw[:-1] if raw.endswith(b"\r") else raw
        s = line.decode("latin-1")
        if i == 1:
            if s != HEADER:
                raise ParseError(1, "first line must be %r" % HEADER)
            continue
        if len(line) > LINE_MAX:
            raise ParseError(i, "line over %d bytes" % LINE_MAX)
        if re.fullmatch(r"[ \t]*", s) or s.startswith("#"):
            continue
        m = re.fullmatch(r"TEXT(?: (.*))?", s, re.S)
        if m:
            body = m.group(1) or ""
            if body == "":
                raise ParseError(i, "TEXT needs text")
            if not _PRINTABLE.match(body):
                raise ParseError(i, "TEXT: non-printable byte")
            steps.append({"kind": "text", "line": i, "text": body})
            keys += len(body)
            continue
        if not _PRINTABLE.match(s):
            raise ParseError(i, "non-printable byte")
        m = re.fullmatch(r"(KEY|DELAY|ENTER|TAB)(?: (.*))?", s)
        if not m:
            raise ParseError(i, "unknown command (%r)" % s.split(" ", 1)[0])
        cmd, arg = m.group(1), m.group(2)
        if cmd in ("ENTER", "TAB"):
            if arg is not None:
                raise ParseError(i, "%s takes no argument" % cmd)
            steps.append({"kind": "key", "line": i, "mods": 0, "usage": _NAMES[cmd]})
            keys += 1
        elif not arg:
            raise ParseError(i, "%s needs an argument" % cmd)
        elif cmd == "KEY":
            mods, usage = _combo(i, arg)
            steps.append({"kind": "key", "line": i, "mods": mods, "usage": usage})
            keys += 1
        else:
            if not re.fullmatch(r"[1-9][0-9]{0,4}", arg) or int(arg) > 65535:
                raise ParseError(i, "DELAY: 1..65535 (%r)" % arg)
            steps.append({"kind": "delay", "line": i, "ms": int(arg)})
            delay += int(arg)
            maxd = max(maxd, int(arg))
    nlines = len(raw_lines)
    if nlines > MAX_LINES:
        raise ParseError(0, "over the lines limit (%d > %d)" % (nlines, MAX_LINES))
    if keys > MAX_KEYS:
        raise ParseError(0, "over the keystrokes limit (%d > %d)" % (keys, MAX_KEYS))
    if maxd > MAX_DELAY:
        raise ParseError(0, "a DELAY over %d ms (%d)" % (MAX_DELAY, maxd))
    estimate = keys * 2 * REPORT_MS + delay
    if estimate > MAX_RUN:
        raise ParseError(0, "over the duration limit (%d > %d ms)" % (estimate, MAX_RUN))
    return {"format": "hid-script", "lines": nlines, "keys": keys, "delay_ms": delay,
            "estimate_ms": estimate, "steps": steps}
