#!/usr/bin/env python3
"""
check_hid_policy.py — the native USB port's policy as a CI gate: the USB-HID family's output
policy (ADR-0036 §8, docs/SECURITY_SCOPE.md §4.8, AKN-1207) and the firmware-update staging
volume's (ADR-0042, AKN-1504).

Scans every C source and header under components/, apps/ and main/ (comments and string literals
removed first, except where a rule reads a literal) plus sdkconfig.defaults, and fails when:

  * a USB stack call or header (TinyUSB `tud_*`/`tusb_*`, esp_tinyusb `tinyusb_*`, "tusb.h",
    "tinyusb.h") appears outside components/akn_usb_transport and components/akn_usb_msc;
  * a akn_usb_transport function is called outside components/akn_hid/akn_hid.c (the
    stack's one owner);
  * the stack can be armed from anywhere but the app: akn_hid_arm() called outside
    apps/app_hid, or anything in main/ (the boot path) calling akn_hid_* at all;
  * the transport's descriptors declare anything but one boot-keyboard HID interface (a CDC,
    MSC, MIDI, audio, vendor, network or mouse descriptor, or a second HID descriptor), use a
    VID other than Espressif's 0x303A, or give the device a serial number string;
  * sdkconfig.defaults enables a USB class other than one HID interface;
  * the policy constants in hid_policy.h differ from ADR-0036 §4;
  * the parser admits a command other than TEXT, ENTER, TAB, KEY and DELAY (no loop, repeat,
    include or jump);
  * a akn_usb_msc function is called outside components/akn_fwupdate/akn_fwupdate.c or
    components/akn_storage/akn_storage.c, the two volume owners (fwstage and storage, ADR-0051);
    akn_fwupdate_arm() is called outside apps/app_fwupdate; akn_storage_request_export() /
    _export_stop() are called outside apps/app_storage (only the Storage app arms and stops the
    export); or main/ calls a akn_fwupdate function that reaches the volume (arm, disarm, check,
    decline, apply) or a akn_storage export request;
  * the MSC component's descriptors declare anything but one MSC interface (a HID, CDC or other
    class), use a VID other than 0x303A, or give the device a serial number string; or
    sdkconfig.defaults enables the MSC class's asynchronous worker or a buffer other than 512 B.

A change to any of these is an ADR-0036 change: it needs its own ADR, and this script changes in
the same PR. Standard library only.

Usage:  scripts/check_hid_policy.py [--root DIR]
"""
import argparse
import re
import sys
from pathlib import Path

TRANSPORT_DIR = "components/akn_usb_transport/"
MSC_DIR = "components/akn_usb_msc/"
MSC_C = MSC_DIR + "usb_msc_hw.c"
MSC_H = MSC_DIR + "include/akn_usb_msc.h"
MSC_OWNER = "components/akn_fwupdate/akn_fwupdate.c"
MSC_OWNERS = (MSC_OWNER, "components/akn_storage/akn_storage.c")
STORAGE_APP_DIR = "apps/app_storage/"
STORAGE_H = "components/akn_storage/include/akn_storage.h"
FW_APP_DIR = "apps/app_fwupdate/"
FW_H = "components/akn_fwupdate/include/akn_fwupdate.h"
TRANSPORT_C = TRANSPORT_DIR + "usb_transport_hw.c"
TRANSPORT_H = TRANSPORT_DIR + "include/akn_usb_transport.h"
OWNER = "components/akn_hid/akn_hid.c"
APP_DIR = "apps/app_hid/"
POLICY_H = "components/akn_hid/include/hid_policy.h"
PARSER_C = "components/akn_hid/hid_script.c"
SDKCONFIG = "sdkconfig.defaults"
POLICY = {"HID_POLICY_MAX_BYTES": 4096, "HID_POLICY_MAX_LINES": 256,
          "HID_POLICY_MAX_KEYS": 2048, "HID_POLICY_MAX_DELAY_MS": 10000,
          "HID_POLICY_MAX_RUN_MS": 120000, "HID_POLICY_REPORT_MS": 10}
COMMANDS = {"TEXT", "ENTER", "TAB", "KEY", "DELAY"}
ESPRESSIF_VID = 0x303A

STACK_CALL = re.compile(r"\b((?:tud|tusb|tinyusb)_[A-Za-z0-9_]+)\s*\(")
STACK_INCLUDE = re.compile(r'#\s*include\s*["<]((?:tusb|tinyusb)[A-Za-z0-9_]*\.h|class/[^">]+)[">]')
TRANSPORT_CALL = re.compile(r"\b(akn_usb_transport_[A-Za-z0-9_]+)\s*\(")
ARM_CALL = re.compile(r"\bakn_hid_arm\s*\(")
SERVICE_CALL = re.compile(r"\b(akn_hid_[A-Za-z0-9_]+)\s*\(")
OTHER_CLASS = re.compile(r"\b(TUD_(?:CDC|MSC|MIDI|AUDIO|VENDOR|DFU|BTH|NCM|ECM|RNDIS|MTP|VIDEO|"
                         r"USBTMC)[A-Z0-9_]*|TUD_HID_REPORT_DESC_(?:MOUSE|CONSUMER|GAMEPAD|"
                         r"GENERIC|SYSTEM_CONTROL|FIDO|ABSMOUSE)[A-Z0-9_]*)\b")
MSC_CALL = re.compile(r"\b(akn_usb_msc_[A-Za-z0-9_]+)\s*\(")
STORAGE_EXPORT_CALL = re.compile(
    r"\b(akn_storage_(?:request_export(?:_stop)?|export_result))\s*\(")
FW_ARM_CALL = re.compile(r"\bakn_fwupdate_arm\s*\(")
FW_VOLUME_CALL = re.compile(r"\b(akn_fwupdate_(?:arm|disarm|check|decline|apply))\s*\(")
MSC_OTHER_CLASS = re.compile(r"\b(TUD_(?:HID|CDC|MIDI|AUDIO|VENDOR|DFU|BTH|NCM|ECM|RNDIS|MTP|VIDEO|"
                             r"USBTMC)[A-Z0-9_]*)\b")
MSC_DESC = re.compile(r"\bTUD_MSC_DESCRIPTOR\s*\(")
HID_DESC = re.compile(r"\bTUD_HID(?:_INOUT)?_DESCRIPTOR\s*\(")
COMMENT = re.compile(r"//[^\n]*|/\*.*?\*/", re.DOTALL)
STRING = re.compile(r"\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'")


def blank(m):
    return re.sub(r"[^\n]", " ", m.group(0))


def strip(text, strings=True):
    text = COMMENT.sub(blank, text)
    return STRING.sub(blank, text) if strings else text


def line_of(text, pos):
    return text.count("\n", 0, pos) + 1


def sources(root):
    for top in ("components", "apps", "main"):
        base = root / top
        if base.is_dir():
            for p in sorted(base.rglob("*")):
                if p.suffix in (".c", ".h") and p.is_file():
                    yield p


def check_sources(root, findings):
    for path in sources(root):
        rel = path.relative_to(root).as_posix()
        raw = path.read_text(encoding="utf-8", errors="replace")
        code = strip(raw)
        nocomment = strip(raw, strings=False)
        in_transport = rel.startswith(TRANSPORT_DIR) or rel.startswith(MSC_DIR)
        if not in_transport:
            for m in STACK_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: USB stack call '{m.group(1)}' "
                                f"outside {TRANSPORT_DIR} and {MSC_DIR}")
            for m in STACK_INCLUDE.finditer(nocomment):
                findings.append(f"{rel}:{line_of(nocomment, m.start())}: USB stack header "
                                f"'{m.group(1)}' outside {TRANSPORT_DIR} and {MSC_DIR}")
            for m in TRANSPORT_CALL.finditer(code):
                if rel != OWNER:
                    findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(1)}' called "
                                    f"outside {OWNER}, the stack's one owner")
            for m in MSC_CALL.finditer(code):
                if rel not in MSC_OWNERS:
                    findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(1)}' called "
                                    f"outside {' / '.join(MSC_OWNERS)}, the volume owners")
        for m in FW_ARM_CALL.finditer(code):
            if not rel.startswith(FW_APP_DIR) and rel not in (FW_H, MSC_OWNER):
                findings.append(f"{rel}:{line_of(code, m.start())}: akn_fwupdate_arm() called "
                                f"outside {FW_APP_DIR} (only the app arms the staging volume)")
        for m in STORAGE_EXPORT_CALL.finditer(code):
            if not rel.startswith(STORAGE_APP_DIR) and rel not in (STORAGE_H, MSC_OWNERS[1]):
                findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(1)}' called "
                                f"outside {STORAGE_APP_DIR} (only the Storage app arms and stops "
                                f"the USB export)")
        for m in ARM_CALL.finditer(code):
            if not rel.startswith(APP_DIR) and rel != "components/akn_hid/include/akn_hid.h" \
                    and rel != OWNER:
                findings.append(f"{rel}:{line_of(code, m.start())}: akn_hid_arm() called "
                                f"outside {APP_DIR} (only the app arms the keyboard)")
        if rel.startswith("main/"):
            for m in SERVICE_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(1)}' on the boot "
                                f"path (main/): nothing there may reach the USB stack")
            for m in FW_VOLUME_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(1)}' on the boot "
                                f"path (main/): nothing there may reach the USB stack")
            for m in STORAGE_EXPORT_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(1)}' on the boot "
                                f"path (main/): nothing there may reach the USB stack")


def check_descriptors(root, findings):
    c = root / TRANSPORT_C
    if not c.is_file():
        findings.append(f"{TRANSPORT_C}: missing")
        return
    code = strip(c.read_text(encoding="utf-8"))
    for m in OTHER_CLASS.finditer(code):
        findings.append(f"{TRANSPORT_C}:{line_of(code, m.start())}: '{m.group(1)}': only one "
                        f"boot-keyboard interface is allowed")
    descs = HID_DESC.findall(code)
    if len(descs) != 1:
        findings.append(f"{TRANSPORT_C}: {len(descs)} HID interface descriptors, not exactly one")
    if "HID_ITF_PROTOCOL_KEYBOARD" not in code or "HID_ITF_PROTOCOL_MOUSE" in code:
        findings.append(f"{TRANSPORT_C}: the HID interface is not a boot keyboard")
    if "TUD_HID_REPORT_DESC_KEYBOARD" not in code:
        findings.append(f"{TRANSPORT_C}: the report descriptor is not the keyboard's")
    m = re.search(r"\.idVendor\s*=\s*([A-Za-z0-9_]+)", code)
    if m is None or m.group(1) != "AKN_USB_VID":
        findings.append(f"{TRANSPORT_C}: idVendor must be AKN_USB_VID")
    sm = re.search(r"\.iSerialNumber\s*=\s*([0-9]+)", code)
    if sm is None or int(sm.group(1)) != 0:
        findings.append(f"{TRANSPORT_C}: the device must have no serial number (iSerialNumber 0)")
    h = root / TRANSPORT_H
    hm = re.search(r"#define\s+AKN_USB_VID\s+0x([0-9A-Fa-f]+)u?", h.read_text(encoding="utf-8")) \
        if h.is_file() else None
    if hm is None or int(hm.group(1), 16) != ESPRESSIF_VID:
        findings.append(f"{TRANSPORT_H}: AKN_USB_VID must be Espressif's 0x303A")


def check_msc_descriptors(root, findings):
    c = root / MSC_C
    if not c.is_file():
        findings.append(f"{MSC_C}: missing")
        return
    code = strip(c.read_text(encoding="utf-8"))
    for m in MSC_OTHER_CLASS.finditer(code):
        findings.append(f"{MSC_C}:{line_of(code, m.start())}: '{m.group(1)}': only one MSC "
                        f"interface is allowed")
    descs = MSC_DESC.findall(code)
    if len(descs) != 1:
        findings.append(f"{MSC_C}: {len(descs)} MSC interface descriptors, not exactly one")
    m = re.search(r"\.idVendor\s*=\s*([A-Za-z0-9_]+)", code)
    if m is None or m.group(1) != "AKN_USB_MSC_VID":
        findings.append(f"{MSC_C}: idVendor must be AKN_USB_MSC_VID")
    sm = re.search(r"\.iSerialNumber\s*=\s*([0-9]+)", code)
    if sm is None or int(sm.group(1)) != 0:
        findings.append(f"{MSC_C}: the device must have no serial number (iSerialNumber 0)")
    h = root / MSC_H
    hm = re.search(r"#define\s+AKN_USB_MSC_VID\s+0x([0-9A-Fa-f]+)u?",
                   h.read_text(encoding="utf-8")) if h.is_file() else None
    if hm is None or int(hm.group(1), 16) != ESPRESSIF_VID:
        findings.append(f"{MSC_H}: AKN_USB_MSC_VID must be Espressif's 0x303A")


def check_sdkconfig(root, findings):
    p = root / SDKCONFIG
    text = p.read_text(encoding="utf-8") if p.is_file() else ""
    hid = re.search(r"^CONFIG_TINYUSB_HID_COUNT=(\d+)\s*$", text, re.MULTILINE)
    if hid is None or int(hid.group(1)) != 1:
        findings.append(f"{SDKCONFIG}: CONFIG_TINYUSB_HID_COUNT must be 1")
    for m in re.finditer(r"^(CONFIG_TINYUSB_[A-Z0-9_]+)=(\S+)\s*$", text, re.MULTILINE):
        name, value = m.groups()
        if name in ("CONFIG_TINYUSB_HID_COUNT", "CONFIG_TINYUSB_DEBUG_LEVEL",
                    "CONFIG_TINYUSB_MSC_ENABLED"):
            continue
        if name == "CONFIG_TINYUSB_MSC_ASYNC_IO" and value == "y":
            findings.append(f"{SDKCONFIG}: {name}=y: no MSC worker task (ADR-0042 §4)")
            continue
        if name == "CONFIG_TINYUSB_MSC_BUFSIZE":
            if value != "512":
                findings.append(f"{SDKCONFIG}: {name}={value}: the MSC buffer is one 512 B sector "
                                f"(ADR-0042 §4)")
            continue
        enabled = value == "y" and re.search(r"_(ENABLED|MODE_[A-Z]+)$", name) is not None
        counted = name.endswith("_COUNT") and value not in ("0", "n")
        if enabled or counted:
            findings.append(f"{SDKCONFIG}: {name}={value} enables a USB class beside the keyboard")


def check_policy(root, findings):
    p = root / POLICY_H
    if not p.is_file():
        findings.append(f"{POLICY_H}: missing")
        return
    code = strip(p.read_text(encoding="utf-8"))
    for name, want in POLICY.items():
        m = re.search(r"#define\s+%s\s+(\d+)u?\b" % name, code)
        if m is None:
            findings.append(f"{POLICY_H}: {name} missing")
        elif int(m.group(1)) != want:
            findings.append(f"{POLICY_H}: {name} is {m.group(1)}, ADR-0036 §4 says {want}")


def check_parser(root, findings):
    p = root / PARSER_C
    if not p.is_file():
        findings.append(f"{PARSER_C}: missing")
        return
    code = strip(p.read_text(encoding="utf-8"), strings=False)
    words = set(re.findall(r'starts_with\s*\(\s*p\s*,\s*n\s*,\s*"([A-Z]+)"', code))
    if words != COMMANDS:
        findings.append(f"{PARSER_C}: the parser admits {sorted(words)}, not exactly "
                        f"{sorted(COMMANDS)} (no loop, repeat, include or jump)")


def check(root):
    findings = []
    check_sources(root, findings)
    check_descriptors(root, findings)
    check_msc_descriptors(root, findings)
    check_sdkconfig(root, findings)
    check_policy(root, findings)
    check_parser(root, findings)
    return findings


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = ap.parse_args(argv)
    findings = check(Path(args.root))
    if findings:
        print("The USB policy does not hold (ADR-0036, ADR-0042, SECURITY_SCOPE §4.8):",
              file=sys.stderr)
        for f in findings:
            print("  " + f, file=sys.stderr)
        return 1
    print("OK: USB policy (HID: one stack owner, armed only by the app, one boot keyboard, "
          "ADR-0036 limits, five commands; staging/storage: two volume owners, one at a time, "
          "each armed only from its app, one MSC interface).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
