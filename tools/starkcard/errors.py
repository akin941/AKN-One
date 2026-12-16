"""starkcard — errors. Standard library only (ADR-0039)."""


class ParseError(Exception):
    """A file does not match its format. `line` is 1-based (0 when no line applies)."""

    def __init__(self, line, message):
        super().__init__("line %d: %s" % (line, message) if line else message)
        self.line = line
        self.message = message
