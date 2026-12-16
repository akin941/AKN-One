#!/usr/bin/env python3
"""
check_lf_ro.py — the 125 kHz RFID and 1-Wire family is read-only by construction (ROADMAP V2 RFID/
1-Wire exit 4, ADR-0034 §4, ADR-0035 §2, docs/SECURITY_SCOPE.md §3). STARK-1107.

Scans every C source and header under components/, apps/ and main/ (comments and string literals
removed first) and fails when:

  * an identifier in the family's code (stark_lf, stark_lf_transport, stark_onewire, app_lf) names
    tag emulation, cloning, spoofing or a tag write (`emulate`, `clone`, `spoof`, `t5577`,
    `em4305`, `write_tag`, `tag_write`, ...);
  * a stark_lf_transport function is called outside components/stark_lf/stark_lf.c (its one
    owner) — the transport's own sources excepted;
  * the transport's 1-Wire bit writer is called anywhere but stark_lf.c's bus adapter;
  * stark_hal_pwm_square (the carrier) is called outside components/stark_lf_transport;
  * the transport's public header declares a function that sends, modulates, emulates or
    writes, other than the one bus-timing writer (`stark_lf_transport_ow_write_bit`);
  * stark_onewire's byte writer is not static, or ow_command_allowed() admits a command other
    than the six read and convert commands (0x33 0xF0 0x55 0xCC 0x44 0xBE).

A new LF or 1-Wire primitive that writes is a SECURITY_SCOPE §3 change: it needs its own ADR,
and this script changes in the same PR. Standard library only.

Usage:  scripts/check_lf_ro.py [--root DIR]
"""
import argparse
import re
import sys
from pathlib import Path

OWNER = "components/stark_lf/stark_lf.c"
TRANSPORT_DIR = "components/stark_lf_transport"
TRANSPORT_H = TRANSPORT_DIR + "/include/stark_lf_transport.h"
ONEWIRE_C = "components/stark_onewire/onewire.c"
ALLOWED_COMMANDS = {0x33, 0xF0, 0x55, 0xCC, 0x44, 0xBE}
# The family's own code: the forbidden-identifier rule applies here. (NFC writes NDEF to our own
# tags under its own scope row, ADR-0020; this rule is about the LF and 1-Wire family.)
FAMILY_DIRS = ("components/stark_lf/", "components/stark_lf_transport/",
               "components/stark_onewire/", "apps/app_lf/")
BUS_WRITER = "stark_lf_transport_ow_write_bit"

FORBIDDEN = re.compile(
    r"\b([A-Za-z0-9_]*(?:emulat|clone|spoof|t5577|em4305|write_tag|tag_write|"
    r"replay_tag|tag_replay)[A-Za-z0-9_]*)\b",
    re.IGNORECASE,
)
TRANSPORT_CALL = re.compile(r"\b(stark_lf_transport_[A-Za-z0-9_]+)\s*\(")
SQUARE_CALL = re.compile(r"\bstark_hal_pwm_square\s*\(")
HEADER_SEND = re.compile(r"\b(stark_lf_transport_[A-Za-z0-9_]*(?:tx|send|modulat|emulat|write|"
                         r"inject|replay)[A-Za-z0-9_]*)\s*\(")
COMMENT_OR_STRING = re.compile(
    r"//[^\n]*|/\*.*?\*/|\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'", re.DOTALL
)


def strip(text):
    return COMMENT_OR_STRING.sub(lambda m: re.sub(r"[^\n]", " ", m.group(0)), text)


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def sources(root):
    for top in ("components", "apps", "main"):
        base = root / top
        if base.is_dir():
            for p in sorted(base.rglob("*")):
                if p.suffix in (".c", ".h") and p.is_file():
                    yield p


def allowed_commands(code):
    """The case labels of ow_command_allowed(), as integers (None when it is not found)."""
    m = re.search(r"bool\s+ow_command_allowed\s*\([^)]*\)\s*\{(.*?)\n\}", code, re.DOTALL)
    if m is None:
        return None
    body = m.group(1)
    names = re.findall(r"case\s+([A-Za-z0-9_]+)\s*:", body)
    return names


def check(root):
    findings = []
    defines = {}
    for path in sources(root):
        code = strip(path.read_text(encoding="utf-8", errors="replace"))
        for m in re.finditer(r"#define\s+(OW_CMD_[A-Z0-9_]+)\s+0x([0-9A-Fa-f]+)u?", code):
            defines[m.group(1)] = int(m.group(2), 16)
    for path in sources(root):
        rel = path.relative_to(root).as_posix()
        code = strip(path.read_text(encoding="utf-8", errors="replace"))
        for m in (FORBIDDEN.finditer(code) if rel.startswith(FAMILY_DIRS) else ()):
            findings.append(f"{rel}:{line_of(code, m.start())}: forbidden identifier "
                            f"'{m.group(1)}' (emulation, cloning or a tag write)")
        in_transport = rel.startswith(TRANSPORT_DIR + "/")
        for m in TRANSPORT_CALL.finditer(code):
            name = m.group(1)
            where = f"{rel}:{line_of(code, m.start())}"
            if in_transport:
                continue
            if rel != OWNER:
                findings.append(f"{where}: '{name}' called outside {OWNER}, the module's owner")
        if not in_transport and SQUARE_CALL.search(code) and not rel.startswith(
                "components/stark_hal/"):
            m = SQUARE_CALL.search(code)
            findings.append(f"{rel}:{line_of(code, m.start())}: the carrier "
                            f"(stark_hal_pwm_square) outside {TRANSPORT_DIR}")
    owner = root / OWNER
    if owner.is_file():
        code = strip(owner.read_text(encoding="utf-8"))
        calls = [m.start() for m in re.finditer(r"\b%s\s*\(" % BUS_WRITER, code)]
        adapters = re.findall(r"static\s+void\s+\w+\s*\(\s*void\s*\*\s*ctx\s*,\s*bool\s+bit\s*\)"
                              r"\s*\{[^}]*\b%s\s*\(" % BUS_WRITER, code)
        if len(calls) != len(adapters) or len(calls) > 1:
            findings.append(f"{OWNER}: '{BUS_WRITER}' must be called once, from the ow_bus_t "
                            f"write adapter only (found {len(calls)} call(s))")
    header = root / TRANSPORT_H
    if header.is_file():
        code = strip(header.read_text(encoding="utf-8"))
        for m in HEADER_SEND.finditer(code):
            if m.group(1) != BUS_WRITER:
                findings.append(f"{TRANSPORT_H}:{line_of(code, m.start())}: transport API "
                                f"'{m.group(1)}' names a send, modulate or write path")
    else:
        findings.append(f"{TRANSPORT_H}: missing")
    ow = root / ONEWIRE_C
    if ow.is_file():
        code = strip(ow.read_text(encoding="utf-8"))
        if not re.search(r"\bstatic\s+void\s+write_byte\s*\(", code):
            findings.append(f"{ONEWIRE_C}: the byte writer must be static (write_byte)")
        names = allowed_commands(code)
        if names is None:
            findings.append(f"{ONEWIRE_C}: ow_command_allowed() not found")
        else:
            values = set()
            for n in names:
                if n not in defines:
                    findings.append(f"{ONEWIRE_C}: ow_command_allowed() admits '{n}', not a "
                                    f"known command constant")
                else:
                    values.add(defines[n])
            if values != ALLOWED_COMMANDS:
                findings.append(f"{ONEWIRE_C}: ow_command_allowed() admits "
                                f"{sorted(hex(v) for v in values)}, not exactly the six read "
                                f"and convert commands")
    else:
        findings.append(f"{ONEWIRE_C}: missing")
    return findings


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = ap.parse_args(argv)
    findings = check(Path(args.root))
    if findings:
        print("The RFID/1-Wire family must stay read-only (ADR-0034 §4, SECURITY_SCOPE §3):",
              file=sys.stderr)
        for f in findings:
            print("  " + f, file=sys.stderr)
        return 1
    print("OK: RFID/1-Wire read-only (one transport owner, one bus writer, six 1-Wire commands).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
