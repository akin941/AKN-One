"""starkcard — the .ir capture (docs/ir-format.md, parsed by components/stark_ir/ir_raw.c).

Tolerant, as the firmware is: comments (`#` to end of line), blank lines and unknown keys are
allowed. `timings` is required; the informational fields (protocol, address, command, toggle,
repeat) are kept as written and re-derived from the timings on the device.
"""
import re

from .errors import ParseError

HEADER = "stark-ir 1"
LINE_MAX = 1700
CARRIER_MIN, CARRIER_MAX = 20000, 60000
_INFO = ("protocol", "address", "command", "toggle", "repeat")


def _num(lineno, s):
    """A timing: decimal, or 0x hex; 1..65535."""
    try:
        v = int(s, 16) if s[:2] in ("0x", "0X") else (int(s) if s.isdigit() else None)
    except ValueError:
        v = None
    if v is None or v < 1 or v > 65535:
        raise ParseError(lineno, "timing out of range 1..65535 (%r)" % s)
    return v


def parse(text):
    out = {"format": "ir", "info": {}}
    seen_header = False
    timings = None
    for lineno, raw in enumerate(text.split("\n"), 1):
        line = raw[:-1] if raw.endswith("\r") else raw
        if len(line) > LINE_MAX:
            raise ParseError(lineno, "line over %d characters" % LINE_MAX)
        hash_at = line.find("#")
        body = (line if hash_at < 0 else line[:hash_at]).strip()
        if not body:
            continue
        if not seen_header:
            if body != HEADER:
                raise ParseError(lineno, "first content line must be %r (%r)" % (HEADER, body))
            seen_header = True
            continue
        key, _, rest = body.partition(" ")
        if key == "timings":
            toks = rest.split()
            if not (1 <= len(toks) <= 256):
                raise ParseError(lineno, "timings: 1..256 values (%d)" % len(toks))
            timings = [_num(lineno, t) for t in toks]
        elif key == "carrier":
            c = rest.strip()
            if not c.isdigit() or not (CARRIER_MIN <= int(c) <= CARRIER_MAX):
                raise ParseError(lineno, "carrier out of range %d..%d (%r)"
                                 % (CARRIER_MIN, CARRIER_MAX, c))
            out["carrier"] = int(c)
        elif key in _INFO:
            out["info"][key] = rest.strip()
        # unknown keys are ignored (the firmware re-derives from the timings)
    if not seen_header:
        raise ParseError(0, "missing %r header" % HEADER)
    if timings is None:
        raise ParseError(0, "missing timings")
    out["timings"] = timings
    out.setdefault("carrier", None)
    return out
