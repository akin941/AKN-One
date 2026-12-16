"""starkcard — the .rf capture (docs/subghz-format.md, parsed by components/stark_subghz/
subghz_raw.c). Strict, as the firmware is: five header lines first in order, then the symbols;
blank lines and inline `#` comments are allowed anywhere.
"""
import re

from .errors import ParseError

HEADER = "stark-subghz 1"
LINE_MAX = 160
FILE_MAX = 24576
FREQ_LO, FREQ_HI = 433050000, 434790000
RATE_LO, RATE_HI = 600, 50000
SYM_MAX = 2048
VAL_MAX = 1000000
SUM_MAX = 2000000


def _dec(lineno, label, s, lo, hi):
    if not re.fullmatch(r"[1-9][0-9]*|0", s):
        raise ParseError(lineno, "%s: canonical decimal expected (%r)" % (label, s))
    v = int(s)
    if v < lo or v > hi:
        raise ParseError(lineno, "%s out of range %d..%d (%d)" % (label, lo, hi, v))
    return v


def _signed(lineno, s):
    if not re.fullmatch(r"-?(?:[1-9][0-9]*)", s):
        raise ParseError(lineno, "symbol: a non-zero canonical integer (%r)" % s)
    v = int(s)
    if abs(v) > VAL_MAX:
        raise ParseError(lineno, "symbol |v| over %d (%d)" % (VAL_MAX, v))
    return v


def parse(text):
    if len(text.encode("latin-1", "replace")) > FILE_MAX:
        raise ParseError(0, "file over %d bytes" % FILE_MAX)
    want = [("stark-subghz 1", None), ("freq", (FREQ_LO, FREQ_HI)), ("mod", None),
            ("rate", (RATE_LO, RATE_HI)), ("symbols", (1, SYM_MAX))]
    out = {"format": "subghz"}
    stage = 0            # 0..4 header lines, 5 symbols
    symbols, nsym = [], None
    for lineno, raw in enumerate(text.split("\n"), 1):
        line = raw[:-1] if raw.endswith("\r") else raw
        if "\x00" in line or any(ord(ch) < 0x20 and ch != "\t" for ch in line):
            raise ParseError(lineno, "control byte")
        hash_at = line.find("#")
        code = line if hash_at < 0 else line[:hash_at]
        if len(code) > LINE_MAX:
            raise ParseError(lineno, "line over %d characters" % LINE_MAX)
        body = code.strip()
        if not body:
            continue
        if stage < 5:
            key = want[stage][0]
            if stage == 0:
                if body != HEADER:
                    raise ParseError(lineno, "expected %r (%r)" % (HEADER, body))
            elif key == "mod":
                m = re.fullmatch(r"mod (ook|2fsk)", body)
                if not m:
                    raise ParseError(lineno, "mod ook|2fsk (%r)" % body)
                out["mod"] = m.group(1)
            else:
                m = re.fullmatch(r"%s (\S+)" % key, body)
                if not m:
                    raise ParseError(lineno, "expected '%s <n>' (%r)" % (key, body))
                out[key] = _dec(lineno, key, m.group(1), *want[stage][1])
            stage += 1
            if stage == 5:
                nsym = out["symbols"]
            continue
        toks = body.split()
        if len(toks) > 16:
            raise ParseError(lineno, "more than 16 symbols on a line")
        for tok in toks:
            if len(symbols) >= nsym:
                raise ParseError(lineno, "more symbols than declared (%d)" % nsym)
            symbols.append(_signed(lineno, tok))
    if stage < 5:
        raise ParseError(0, "file ends before the symbols")
    if len(symbols) != nsym:
        raise ParseError(0, "%d symbols, %d declared" % (len(symbols), nsym))
    _check_symbols(symbols)
    out["symbols_list"] = symbols
    return out


def _check_symbols(sym):
    if sym and sym[0] < 0:
        raise ParseError(0, "the first symbol must be positive")
    total = 0
    for i, v in enumerate(sym):
        if i and (v > 0) == (sym[i - 1] > 0):
            raise ParseError(0, "symbols must alternate in sign (at #%d)" % (i + 1))
        total += abs(v)
    if total > SUM_MAX:
        raise ParseError(0, "the symbols span over %d us (%d)" % (SUM_MAX, total))
