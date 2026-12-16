"""starkcard — read, check and export the files STARK ONE writes to the card (ADR-0039).

Standard library only, read-only: it parses and reports, and never transmits, writes to a device
or a card, opens a network connection, or bundles any codes, keys or third-party data.
"""
from .errors import ParseError
from .registry import detect, parse

__all__ = ["ParseError", "detect", "parse"]
