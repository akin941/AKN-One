"""starkcard — the HID run record (docs/hid-format.md, written by components/stark_hid/
hid_record.c). What ran, not what was typed. This is the reference reader.
"""
import re

from ._util import Cursor, uint
from .errors import ParseError

HEADER = "# stark-one hid run v1"
MAX_LINE = 127
_ENDS = ("done", "key", "unplug", "suspend", "disarm")


def parse(text):
    c = Cursor(text, MAX_LINE)
    c.expect(HEADER)
    out = {"format": "hid-record"}
    ln, line = c.take()
    m = re.match(r"\Ascript name=([A-Za-z0-9._-]{1,32}) bytes=(\d+) hash=0x([0-9a-f]{8}) "
                 r"lines=(\d+) keys=(\d+)\Z", line)
    if m is None:
        raise ParseError(ln, "script line (%r)" % line)
    out["script"] = {"name": m.group(1), "bytes": uint(ln, "bytes", m.group(2), 0, 4294967295),
                     "hash": int(m.group(3), 16), "lines": uint(ln, "lines", m.group(4), 0, 65535),
                     "keys": uint(ln, "keys", m.group(5), 0, 4294967295)}
    ln, line = c.take()
    m = re.match(r"\Arun end=(\w+) keys=(\d+) ms=(\d+) line=(\d+) stream=0x([0-9a-f]{8})\Z", line)
    if m is None:
        raise ParseError(ln, "run line (%r)" % line)
    if m.group(1) not in _ENDS:
        raise ParseError(ln, "end: one of %s (%r)" % (", ".join(_ENDS), m.group(1)))
    out["run"] = {"end": m.group(1), "keys": uint(ln, "keys", m.group(2), 0, 4294967295),
                  "ms": uint(ln, "ms", m.group(3), 0, 4294967295),
                  "line": uint(ln, "line", m.group(4), 0, 65535), "stream": int(m.group(5), 16)}
    c.expect("-- end --")
    c.done()
    return out
