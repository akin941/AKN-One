#!/usr/bin/env python3
"""
stage.py — the fwupdate test image's volume seed (AKN-1506, ADR-0044; AKN-0035, ADR-0083):
the image's own application binary, which the fake host (components/akn_usb_msc) puts in
place as firmware.bin when the app arms the update.

  good.bin     the binary itself: this chip, this project, the running secure version, its own
               appended SHA-256 — the image a real owner would copy

The other two staged variants are edits of the one full copy made in place by the fake host:
  badhash.bin  the last byte of the appended SHA-256 flipped (FW_REJ_SHA_MISMATCH)
  other.bin    another project's name in the app descriptor (FW_REJ_WRONG_PROJECT), before the
               size or the hash is reached

One full copy fits the unchanged 4 MB fwstage partition; after AKN-0034 the app passed
2.05 MB, so two copies plus the 64 KB wrong-project file no longer do (4 198 400 B before FAT
overhead). See ADR-0083.

Usage: stage.py <app.bin> <seed-dir>
"""
import struct
import sys
from pathlib import Path

DESC_OFFSET = 24 + 8          # the image header, then the first segment's header
DESC_MAGIC = 0xABCD5432


def main():
    app = Path(sys.argv[1]).read_bytes()
    seed = Path(sys.argv[2])
    seed.mkdir(parents=True, exist_ok=True)
    if app[0] != 0xE9 or struct.unpack_from("<I", app, DESC_OFFSET)[0] != DESC_MAGIC:
        sys.exit("stage.py: %s is not an ESP-IDF app image with a descriptor" % sys.argv[1])
    # Stale derivatives from an older build's seed directory must not be packed again.
    for name in ("badhash.bin", "other.bin"):
        (seed / name).unlink(missing_ok=True)
    (seed / "good.bin").write_bytes(app)
    print("stage.py: good.bin %d B (badhash and other derived in place by the fake host)" %
          len(app))


if __name__ == "__main__":
    main()
