"""starkcard — the .nfc tag dump (docs/nfc-format.md, parsed by components/stark_nfc/nfc_dump.c).

Strict, matching the firmware's own parser: upper-case hex, whole-line `#` comments only, no CR,
no blank lines between fields, the fields in order, then exactly `pages` numbered page lines, and
nothing after.
"""
import re

from .errors import ParseError

HEADER = "stark-nfc 1"
TECHS = ("UNKNOWN", "NTAG213", "NTAG215", "NTAG216", "ULTRALIGHT", "TYPE2", "CLASSIC_MINI",
         "CLASSIC_1K", "CLASSIC_4K", "ISO_DEP")
MAX_PAGES = 231


def _dec(lineno, label, s, hi):
    """1..4 digits, no leading zero, <= hi (the firmware's parse_dec)."""
    if not (1 <= len(s) <= 4) or (len(s) > 1 and s[0] == "0") or not s.isdigit():
        raise ParseError(lineno, "%s: a small decimal (%r)" % (label, s))
    v = int(s)
    if v > hi:
        raise ParseError(lineno, "%s over %d (%d)" % (label, hi, v))
    return v


def _hex_upper(lineno, label, s, nbytes):
    if len(s) != 2 * nbytes or not re.fullmatch(r"[0-9A-F]+", s):
        raise ParseError(lineno, "%s: %d upper-case hex digits (%r)" % (label, 2 * nbytes, s))
    return s


def _field(lineno, line, key):
    pre = key + " "
    if not line.startswith(pre) or len(line) <= len(pre):
        raise ParseError(lineno, "expected '%s <value>' (%r)" % (key, line))
    return line[len(pre):]


def parse(text):
    # The firmware does not strip CR; a CR makes a field fail. Skip only whole-line '#' comments.
    lines = [(i, ln) for i, ln in enumerate(text.split("\n"), 1)]
    if lines and lines[-1][1] == "" and text.endswith("\n"):
        lines = lines[:-1]
    sig = [(i, ln) for i, ln in lines if not ln.startswith("#")]
    c = iter(sig)

    def take(lineno_hint):
        try:
            return next(c)
        except StopIteration:
            raise ParseError(lineno_hint, "file ends early")

    i, line = take(1)
    if line != HEADER:
        raise ParseError(i, "first line must be %r (%r)" % (HEADER, line))
    out = {"format": "nfc"}
    i, line = take(i + 1)
    uid = _field(i, line, "uid")
    if len(uid) not in (8, 14, 20):
        raise ParseError(i, "uid: 8, 14 or 20 hex digits (%r)" % uid)
    out["uid"] = _hex_upper(i, "uid", uid, len(uid) // 2)
    i, line = take(i + 1)
    out["atqa"] = _hex_upper(i, "atqa", _field(i, line, "atqa"), 2)
    i, line = take(i + 1)
    out["sak"] = _hex_upper(i, "sak", _field(i, line, "sak"), 1)
    i, line = take(i + 1)
    tech = _field(i, line, "tech")
    if tech not in TECHS:
        raise ParseError(i, "tech: an unknown name (%r)" % tech)
    out["tech"] = tech
    i, line = take(i + 1)
    npages = _dec(i, "pages", _field(i, line, "pages"), MAX_PAGES)
    out["pages"] = npages
    out["page_data"] = []
    for want in range(npages):
        i, line = take(i + 1)
        m = re.fullmatch(r"page (\d{1,4}) ([0-9A-F]{8})", line)
        if m is None:
            raise ParseError(i, "page line (%r)" % line)
        idx = _dec(i, "page index", m.group(1), MAX_PAGES - 1)
        if idx != want:
            raise ParseError(i, "page %d out of order (expected %d)" % (idx, want))
        out["page_data"].append(m.group(2))
    try:
        i, line = next(c)
        raise ParseError(i, "content after the last page")
    except StopIteration:
        pass
    return out
