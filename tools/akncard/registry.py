"""akncard — recognise a file by its header line and dispatch to its parser (ADR-0039).

A format is never chosen by the file's name. The firmware-log formats (lf, wifi, hid-record) and
the HID script put a header on the very first line, and that header begins with '#'. The capture
formats (ir, rf, nfc) put theirs on the first line that is not blank and not a comment, so a
comment may precede it.
"""
from . import hid_record, hid_script, ir, lf, nfc, subghz, wifi
from ._util import split_lines
from .errors import ParseError

# Header on the literal first line.
_FIRST_LINE = {
    lf.HEADER: lf,
    wifi.HEADER: wifi,
    wifi.HEADER_V1: wifi,
    hid_record.HEADER: hid_record,
    hid_script.HEADER: hid_script,
}
# Header on the first non-blank, non-comment line (the capture formats, AKN-1402).
_FIRST_CONTENT = {ir.HEADER: ir, subghz.HEADER: subghz, nfc.HEADER: nfc}


def register_content(header, module):
    _FIRST_CONTENT[header] = module


def _first_content_line(lines):
    for lineno, line in lines:
        s = line.strip()
        if s and not s.startswith("#"):
            return line
    return None


def detect(text):
    """The module for `text`, or None when no header is recognised."""
    lines = split_lines(text)
    if not lines:
        return None
    mod = _FIRST_LINE.get(lines[0][1])
    if mod is not None:
        return mod
    content = _first_content_line(lines)
    return _FIRST_CONTENT.get(content) if content is not None else None


def parse(text):
    """Detect and parse. Raises ParseError when nothing is recognised or parsing fails."""
    mod = detect(text)
    if mod is None:
        raise ParseError(0, "unrecognised file (no known header)")
    return mod.parse(text)
