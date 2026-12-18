#!/usr/bin/env python3
"""
check_emu_image.py — prove an emulator test image is the production firmware with
exactly the substitutions its own contract allows (ADR-0032). Two images, two
separate allowlists — one image's allowance never widens the other's:

  storage (build/emu-storage, test/emu/storage_image) — five substitutions: the storage medium (ADR-0018 §3,
TASKS.md AKN-0201), the NFC transport (ADR-0020 §3, AKN-0402), the module
EEPROM transport (ADR-0021 §6, AKN-0502), the Sub-GHz transport (ADR-0022 §3,
AKN-0601) and the lab transport (ADR-0023 §2, AKN-0701: the fifth and last);
    its partition table is production's plus partitions of its own.
  radio (build/emu-radio, test/emu/radio_image) — nine substitutions: the Wi-Fi
    and BLE transports (ADR-0032, AKN-1007), the BLE advertising port
    (ADR-0053, AKN-0010), the BLE GATT client port (ADR-0062, AKN-0012), the
    Network Toolkit station/socket port (ADR-0065, AKN-0016), the raw-L2
    ARP attack port (ADR-0071, AKN-0022), the Node Link ESP-NOW port (ADR-0077,
    AKN-0030) and the WPS air port (ADR-0082, AKN-0034) from
    test/emu/radio_image/components/,
    and the storage medium (ADR-0033, AKN-1008) from the storage image's own
    directory (one source, two images); its partition table is production's
    plus the `emufat` row and nothing else.
  lf (build/emu-lf, test/emu/lf_image) — three substitutions: the LF module transport
    (ADR-0035, AKN-1104) from test/emu/lf_image/components/, and the module EEPROM
    transport and the storage medium from the storage image's own directories; its
    partition table is production's plus the `emufat` row and nothing else.
  usb (build/emu-usb, test/emu/usb_image) — three substitutions: the USB transport
    (ADR-0037, AKN-1204) and the MSC component (AKN-0003, ADR-0051) from
    test/emu/usb_image/components/, and the storage medium from the storage image's own
    directory; its partition table is production's plus the `emufat` row and nothing else.
  fwupdate (build/emu-fwupdate, test/emu/fwupdate_image) — one substitution: the staging
    volume's MSC component (ADR-0044, AKN-1506), a fake host, from
    test/emu/fwupdate_image/components/; its partition table is production's exactly (the
    dual-OTA layout under test is the real one), with no row added.


Compares two finished builds:
  * the component sets must be identical;
  * every component must come from the same place with the same sources,
    requirements and include directories — except `akn_storage_medium`,
    `akn_nfc_transport`, `akn_module_transport`, `akn_subghz_transport` and
    `akn_lab_transport`, which must come from
    test/emu/storage_image/components/;
    managed (registry) components are compared by their name, since each
    project keeps its own managed_components/ copy;
  * the resolved sdkconfig must be identical;
  * the partition table must match as the image's contract says (rows are
    compared, comments ignored).

Usage:
  check_emu_image.py [--image storage|radio|lf|usb|fwupdate] [--prod build]
                     [--emu build/emu-<image>]
                     [--prod-partitions partitions.csv]
                     [--emu-partitions test/emu/<image>_image/partitions.csv]

Exit status 0 when the images differ only as allowed, 1 otherwise.
"""
import argparse
import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
SUBSTITUTED = ("akn_storage_medium", "akn_nfc_transport", "akn_module_transport",
               "akn_subghz_transport", "akn_lab_transport")
MAX_SUBSTITUTIONS = 5  # ADR-0023: no sixth, whatever a later task would like
SUBSTITUTE_DIRS = {name: "test/emu/storage_image/components/" + name for name in SUBSTITUTED}

# ADR-0032: the radio test image's own, separate allowlist; ADR-0033 added the storage
# medium by name (built from the storage image's directory); ADR-0053 added the BLE
# advertising port's fake seam; ADR-0062 the GATT client port; ADR-0065 the Network
# Toolkit station/socket port; ADR-0071 the raw-L2 ARP attack port; ADR-0077 the Node Link ESP-NOW port. Exactly these eight.
RADIO_SUBSTITUTED = ("akn_wifi_transport", "akn_ble_transport", "akn_ble_attack",
                     "akn_ble_gatt", "akn_net_toolkit", "akn_net_attack",
                     "akn_node_link", "akn_wifi_attack", "akn_storage_medium")
RADIO_MAX_SUBSTITUTIONS = 9
RADIO_EXTRA_PARTITIONS = ("emufat",)  # ADR-0033 §2: the medium's volume, nothing else
# ADR-0035 §3: the LF test image's own allowlist. The LF transport from its own directory; the
# module EEPROM transport and the storage medium by name from the storage image's directories.
LF_SUBSTITUTED = ("akn_lf_transport", "akn_module_transport", "akn_storage_medium")
LF_MAX_SUBSTITUTIONS = 3
LF_EXTRA_PARTITIONS = ("emufat",)
# ADR-0037: the USB test image's own allowlist; ADR-0051 added the MSC component by name (the
# Storage app's USB export fake). The USB transport and the MSC component from their own
# directories; the storage medium by name from the storage image's directory.
USB_SUBSTITUTED = ("akn_usb_transport", "akn_storage_medium", "akn_usb_msc")
USB_MAX_SUBSTITUTIONS = 3
USB_EXTRA_PARTITIONS = ("emufat",)
# ADR-0044: the firmware-update test image's own allowlist. The staging volume's MSC component (a
# fake host) and nothing else; production's partition table, not one row more.
FWUPDATE_SUBSTITUTED = ("akn_usb_msc",)
FWUPDATE_MAX_SUBSTITUTIONS = 1
IMAGES = ("storage", "radio", "lf", "usb", "fwupdate")


def contract(image):
    """The substitution contract of one test image: names, cap, where the substitutes
    must come from, and whether the partition table may add rows. Read at call time,
    so a contract is never cached apart from its constants."""
    if image == "radio":
        names, cap, adr = (RADIO_SUBSTITUTED, RADIO_MAX_SUBSTITUTIONS,
               "ADR-0032/ADR-0033/ADR-0053/ADR-0062/ADR-0065/ADR-0071/ADR-0077/ADR-0082")
        extra_names = RADIO_EXTRA_PARTITIONS
    elif image == "lf":
        names, cap, adr = LF_SUBSTITUTED, LF_MAX_SUBSTITUTIONS, "ADR-0035"
        extra_names = LF_EXTRA_PARTITIONS
    elif image == "usb":
        names, cap, adr = USB_SUBSTITUTED, USB_MAX_SUBSTITUTIONS, "ADR-0037/ADR-0051"
        extra_names = USB_EXTRA_PARTITIONS
    elif image == "fwupdate":
        names, cap, adr = FWUPDATE_SUBSTITUTED, FWUPDATE_MAX_SUBSTITUTIONS, "ADR-0044"
        extra_names = ()
    elif image == "storage":
        names, cap, adr = SUBSTITUTED, MAX_SUBSTITUTIONS, "ADR-0023"
        extra_names = None  # any rows after production's (ADR-0018 §3)
    else:
        raise ValueError("unknown image %r" % image)
    base = "test/emu/%s_image/components/" % image
    dirs = {n: base + n for n in names}
    if image == "radio":
        dirs["akn_storage_medium"] = SUBSTITUTE_DIRS["akn_storage_medium"]  # ADR-0033 §1
    if image == "lf":  # ADR-0035 §3: one source per fake
        dirs["akn_module_transport"] = SUBSTITUTE_DIRS["akn_module_transport"]
        dirs["akn_storage_medium"] = SUBSTITUTE_DIRS["akn_storage_medium"]
    if image == "usb":  # ADR-0037: the card's fake from its one source
        dirs["akn_storage_medium"] = SUBSTITUTE_DIRS["akn_storage_medium"]
    return {"image": image, "names": tuple(names), "max": cap, "adr": adr, "dirs": dirs,
            "extra_partitions": image != "fwupdate", "extra_names": extra_names}
COMPARED_FIELDS = ("sources", "include_dirs", "reqs", "priv_reqs")


def normalise(path, root, build_dir):
    """A component path, made comparable across the two projects: generated
    files relative to their build directory, everything else relative to the
    repository, with each project's managed_components/ folded together."""
    if path.startswith(build_dir + "/"):
        return "<build>/" + path[len(build_dir) + 1:]
    rel = path[len(root):].lstrip("/") if path.startswith(root) else path
    marker = "managed_components/"
    return marker + rel.split(marker, 1)[1] if marker in rel else rel


def compare_components(prod, emu, root, image="storage"):
    """Failure messages for two project_description.json dicts; root is the
    repository both builds' component paths are under; image names the contract."""
    c = contract(image)
    failures = []
    if len(c["names"]) > c["max"]:
        failures.append("%d substitutions are listed; %s allows at most %d"
                        % (len(c["names"]), c["adr"], c["max"]))
    a = {c for c in prod["build_components"] if c}
    b = {c for c in emu["build_components"] if c}
    if a != b:
        failures.append("component sets differ: only production %s, only test image %s"
                        % (sorted(a - b), sorted(b - a)))
    ia, ib = prod["build_component_info"], emu["build_component_info"]
    for name in sorted(a & b):
        da = normalise(ia[name]["dir"], root, prod["build_dir"])
        db = normalise(ib[name]["dir"], root, emu["build_dir"])
        if name in c["names"]:
            if not db.endswith(c["dirs"][name]):
                failures.append("%s not substituted: test image uses %s" % (name, db))
            continue
        if da != db:
            failures.append("%s comes from %s in production but %s in the test image"
                            % (name, da, db))
            continue
        for field in COMPARED_FIELDS:
            fa = [normalise(x, root, prod["build_dir"]) for x in ia[name].get(field) or []]
            fb = [normalise(x, root, emu["build_dir"]) for x in ib[name].get(field) or []]
            if sorted(fa) != sorted(fb):
                failures.append("%s: %s differ" % (name, field))
    return failures


def compare_sdkconfig(prod, emu):
    keys = sorted(k for k in set(prod) | set(emu) if prod.get(k) != emu.get(k))
    return ["sdkconfig differs: %s" % ", ".join(keys)] if keys else []


def partition_rows(text):
    rows = []
    for line in text.splitlines():
        line = line.split("#", 1)[0].strip()
        if line:
            rows.append(tuple(cell.strip() for cell in line.split(",")))
    return rows


def compare_partitions(prod_text, emu_text, allow_extra=True, extra_names=None):
    """Production's rows must come first, unchanged. allow_extra=False: nothing after
    them; extra_names (a tuple): exactly those partitions after them, in that order."""
    prod, emu = partition_rows(prod_text), partition_rows(emu_text)
    if emu[:len(prod)] != prod:
        return ["test partition table does not start with the production table"]
    if not allow_extra and emu != prod:
        return ["test partition table adds rows; this image's contract allows none"]
    if extra_names is not None:
        added = tuple(row[0] for row in emu[len(prod):])
        if added != tuple(extra_names):
            return ["test partition table adds %s; this image's contract allows exactly %s"
                    % (list(added), list(extra_names))]
    return []


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--image", choices=IMAGES, default="storage")
    ap.add_argument("--prod", default=str(ROOT / "build"))
    ap.add_argument("--emu", default=None)
    ap.add_argument("--prod-partitions", default=str(ROOT / "partitions.csv"))
    ap.add_argument("--emu-partitions", default=None)
    args = ap.parse_args(argv)
    c = contract(args.image)
    emu_build = args.emu or str(ROOT / ("build/emu-" + args.image))
    emu_parts = args.emu_partitions or str(ROOT / ("test/emu/%s_image/partitions.csv"
                                                    % args.image))

    def load(build, name):
        return json.loads((Path(build) / name).read_text())

    prod_desc = load(args.prod, "project_description.json")
    emu_desc = load(emu_build, "project_description.json")
    # Production's project_path is the repository both builds draw from.
    failures = compare_components(prod_desc, emu_desc, prod_desc["project_path"], args.image)
    failures += compare_sdkconfig(load(args.prod, "config/sdkconfig.json"),
                                  load(emu_build, "config/sdkconfig.json"))
    failures += compare_partitions(Path(args.prod_partitions).read_text(),
                                   Path(emu_parts).read_text(), c["extra_partitions"],
                                   c["extra_names"])
    for f in failures:
        print("FAIL: " + f, file=sys.stderr)
    if failures:
        return 1
    print("OK: the %s test image differs from production only in %s%s."
          % (args.image, " and ".join(c["names"]),
             " (and its extra partition)" if c["extra_partitions"] else ""))
    return 0


if __name__ == "__main__":
    sys.exit(main())
