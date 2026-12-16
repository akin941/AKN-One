#!/usr/bin/env python3
"""
stage.py — the fwupdate test image's volume seed (STARK-1506, ADR-0044): three files made from
the image's own application binary, which the fake host (components/stark_usb_msc) puts in place
as firmware.bin when the app arms the update.

  good.bin     the binary itself: this chip, this project, the running secure version, its own
               appended SHA-256 — the image a real owner would copy
  badhash.bin  the same bytes with the last byte of the appended SHA-256 flipped: every check
               passes until the hash (FW_REJ_SHA_MISMATCH)
  other.bin    the first 64 KB with another project's name in the app descriptor: refused at the
               descriptor (FW_REJ_WRONG_PROJECT), before the size or the hash is reached

Usage: stage.py <app.bin> <seed-dir>
"""
import struct
import sys
from pathlib import Path

DESC_OFFSET = 24 + 8          # the image header, then the first segment's header
DESC_MAGIC = 0xABCD5432
PROJECT_OFFSET = DESC_OFFSET + 48
OTHER_PROJECT = b"another-project"
OTHER_BYTES = 64 * 1024


def main():
    app = Path(sys.argv[1]).read_bytes()
    seed = Path(sys.argv[2])
    seed.mkdir(parents=True, exist_ok=True)
    if app[0] != 0xE9 or struct.unpack_from("<I", app, DESC_OFFSET)[0] != DESC_MAGIC:
        sys.exit("stage.py: %s is not an ESP-IDF app image with a descriptor" % sys.argv[1])
    (seed / "good.bin").write_bytes(app)
    bad = bytearray(app)
    bad[-1] ^= 0xFF
    (seed / "badhash.bin").write_bytes(bytes(bad))
    other = bytearray(app[:OTHER_BYTES])
    other[PROJECT_OFFSET:PROJECT_OFFSET + 32] = OTHER_PROJECT.ljust(32, b"\0")
    (seed / "other.bin").write_bytes(bytes(other))
    print("stage.py: good.bin %d B, badhash.bin %d B, other.bin %d B" %
          (len(app), len(bad), len(other)))


if __name__ == "__main__":
    main()
