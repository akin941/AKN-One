"""starkcard — shared parsing helpers (ADR-0039). Standard library only."""
import re

from .errors import ParseError

HEX_RE = re.compile(r"\A[0-9a-f]+\Z")


def split_lines(text):
    """The file's lines, each without its trailing newline and a single CR before it. A final
    newline does not add an empty line; its absence is fine. Returns a list of (lineno, text)."""
    if text.endswith("\n"):
        text = text[:-1]
    out = []
    for i, raw in enumerate(text.split("\n"), 1):
        out.append((i, raw[:-1] if raw.endswith("\r") else raw))
    return out


def uint(line, label, s, lo, hi):
    """A canonical unsigned decimal in [lo, hi]: no sign, no leading zero (except "0"), digits
    only. Raises ParseError(line, ...)."""
    if not s or not s.isdigit() or (len(s) > 1 and s[0] == "0"):
        raise ParseError(line, "%s: not a number (%r)" % (label, s))
    v = int(s)
    if v < lo or v > hi:
        raise ParseError(line, "%s out of range %d..%d (%d)" % (label, lo, hi, v))
    return v


def hex_field(line, label, s, digits):
    """Exactly `digits` lower-case hex digits. Returns the int."""
    if len(s) != digits or not HEX_RE.match(s):
        raise ParseError(line, "%s: %d lower-case hex digits expected (%r)" % (label, digits, s))
    return int(s, 16)


class Cursor:
    """A line cursor over split_lines() output, for the strict log formats."""

    def __init__(self, text, max_line=None):
        self.lines = split_lines(text)
        if max_line is not None:
            for lineno, line in self.lines:
                if len(line) > max_line:
                    raise ParseError(lineno, "line over %d bytes" % max_line)
        self.i = 0

    def at_end(self):
        return self.i >= len(self.lines)

    def peek(self):
        if self.at_end():
            raise ParseError(self._next_no(), "file ends early")
        return self.lines[self.i]

    def take(self):
        lineno, line = self.peek()
        self.i += 1
        return lineno, line

    def expect(self, want):
        lineno, line = self.take()
        if line != want:
            raise ParseError(lineno, "expected %r (%r)" % (want, line))
        return lineno

    def done(self):
        if not self.at_end():
            lineno, _ = self.lines[self.i]
            raise ParseError(lineno, "content after the end of the file")

    def _next_no(self):
        return self.lines[-1][0] + 1 if self.lines else 1
