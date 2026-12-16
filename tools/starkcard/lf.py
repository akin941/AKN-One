"""starkcard — the LF read file (docs/lf-format.md, written by components/stark_lf/lf_log.c).

The firmware has no reader for this file; this parser is the reference. Grammar from the format
document: ASCII, one record per line, LF endings, no blank lines, the lines in order.
"""
import re

from ._util import Cursor, hex_field, uint
from .errors import ParseError

HEADER = "# stark-one lf read v1"
MAX_LINE = 95
_ROM_RE = re.compile(r"\A([0-9a-f]{2})-([0-9a-f]{12})-([0-9a-f]{2})\Z")


def _tag(lineno, line):
    p = line.split(" ")
    if line == "tag none":
        return {"kind": "none"}
    if p[:2] == ["tag", "em4100"] and len(p) == 6:
        f = _fields(lineno, p[2:], ("version", "id", "rate", "frames"))
        _require_hex_prefix(lineno, f, ("version", "id"))
        if f["rate"] not in ("32", "64"):
            raise ParseError(lineno, "rate: expected 32 or 64 (%r)" % f["rate"])
        return {"kind": "em4100", "version": hex_field(lineno, "version", f["version"][2:], 2),
                "id": hex_field(lineno, "id", f["id"][2:], 8), "rate": int(f["rate"]),
                "frames": uint(lineno, "frames", f["frames"], 1, 65535)}
    if p[:2] == ["tag", "hid"] and len(p) in (5, 6) and all("=" in x for x in p[2:]):
        f = dict(x.split("=", 1) for x in p[2:])
        if f.get("bits") == "26" and set(f) == {"bits", "facility", "card", "frames"}:
            return {"kind": "hid", "bits": 26,
                    "facility": uint(lineno, "facility", f["facility"], 0, 255),
                    "card": uint(lineno, "card", f["card"], 0, 65535),
                    "frames": uint(lineno, "frames", f["frames"], 1, 65535)}
        if set(f) == {"bits", "data", "frames"} and f.get("data", "").startswith("0x"):
            return {"kind": "hid", "bits": uint(lineno, "bits", f["bits"], 1, 255),
                    "data": hex_field(lineno, "data", f["data"][2:], 11),
                    "frames": uint(lineno, "frames", f["frames"], 1, 65535)}
    raise ParseError(lineno, "not a tag line (%r)" % line)


def _fields(lineno, items, names):
    f = {}
    for item in items:
        if "=" not in item:
            raise ParseError(lineno, "not key=value (%r)" % item)
        k, v = item.split("=", 1)
        f[k] = v
    if set(f) != set(names):
        raise ParseError(lineno, "fields %s expected" % ", ".join(names))
    return f


def _require_hex_prefix(lineno, f, keys):
    for k in keys:
        if not f[k].startswith("0x"):
            raise ParseError(lineno, "%s must be 0x hex (%r)" % (k, f[k]))


def _dev(lineno, line):
    m = re.match(r"\Adev rom=(\S+) family=(\S+)(.*)\Z", line)
    if m is None:
        raise ParseError(lineno, "not a dev line (%r)" % line)
    rom, family, tail = m.group(1), m.group(2), m.group(3)
    mr = _ROM_RE.match(rom)
    if mr is None:
        raise ParseError(lineno, "rom: <ff>-<12 hex>-<ff> expected (%r)" % rom)
    dev = {"rom": rom, "family_byte": int(mr.group(1), 16), "serial": mr.group(2),
           "crc": int(mr.group(3), 16), "family": family}
    if tail == "":
        dev["temp"] = None
    elif tail == " temp=failed":
        dev["temp"] = "failed"
    else:
        mt = re.match(r"\A temp=(-?)(\d+)\.(\d{4}) res=(9|10|11|12)\Z", tail)
        if mt is None:
            raise ParseError(lineno, "temp/res (%r)" % tail.strip())
        sign = -1 if mt.group(1) else 1
        dev["temp_c"] = round(sign * (int(mt.group(2)) + int(mt.group(3)) / 10000.0), 4)
        dev["resolution"] = int(mt.group(4))
    return dev


def parse(text):
    c = Cursor(text, MAX_LINE)
    c.expect(HEADER)
    out = {"format": "lf"}
    ln, line = c.take()
    out["tag"] = _tag(ln, line)
    ln, line = c.take()
    if line == "onewire none":
        out["onewire"] = None
        out["devices"] = []
    else:
        m = re.match(r"\Aonewire devices=(\d+)\Z", line)
        if m is None:
            raise ParseError(ln, "onewire line (%r)" % line)
        n = uint(ln, "devices", m.group(1), 0, 8)
        out["onewire"] = n
        out["devices"] = [_dev(*c.take()) for _ in range(n)]
    c.expect("-- end --")
    c.done()
    return out
