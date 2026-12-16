#!/usr/bin/env python3
"""
check_layers.py — enforce the component layer rules (ARCHITECTURE.md §2, §10).

Parses the REQUIRES / PRIV_REQUIRES lists of every idf_component_register()
in components/*/, apps/*/ and main/, and fails on any dependency the layer
table below does not allow. Standard library only; STARK-0100.

Rules (ARCHITECTURE.md §10 documents the same table):
  * a component may require a strictly lower layer, `stark_err` (universal),
    a platform component (anything not stark_* / app_*), or an edge on the
    explicit SIDEWAYS allowlist;
  * PURE components (all-pure L2, and stark_err) may require no platform
    component;
  * only `main` (the composition root) may require an app_*; apps never
    require each other;
  * every stark_* component must appear in LAYERS — a new component fails as
    "unclassified" until its layer is decided and written down here and in
    ARCHITECTURE.md §10, in the same change.

Usage:  scripts/check_layers.py [--root DIR]
"""
import argparse
import re
import sys
from pathlib import Path

UNIVERSAL = "stark_err"

LAYERS = {
    "stark_board": 0,
    "stark_hal": 1,
    "stark_log": 1,
    "stark_storage_medium": 1,  # hardware port (ADR-0018 §2)
    "stark_nfc_transport": 1,  # the PN532's I2C port (ADR-0020 §2), the RC522's SPI port (ADR-0045)
    "stark_module_transport": 1,  # ID EEPROMs' I2C port (ADR-0021 §6)
    "stark_usb_transport": 1,  # the native USB port, esp_tinyusb (ADR-0036, STARK-1204)
    "stark_usb_msc": 1,  # the fwstage volume as one USB MSC interface (ADR-0042, STARK-1504)
    "stark_gfx": 2,
    # The 1-Wire protocol core (STARK-1103, ADR-0034): all-pure until STARK-1105.
    "stark_onewire": 2,
    "stark_event": 3,  # L2 core + L3 port
    "stark_input": 3,  # L2 core + L3 service
    "stark_display": 3,
    "stark_buzzer": 3,
    "stark_diag": 3,
    "stark_storage": 3,  # L2 core + L3 task
    "stark_settings": 3,  # L2 core + L3 NVS port
    "stark_ir": 3,  # L2 codec core + L3 RMT port (STARK-0301…0304)
    "stark_nfc": 3,  # L2 NFC core + L3 PN532 task (STARK-0401…0405)
    "stark_module": 3,  # L2 descriptor and discovery core + L3 task (STARK-0501…0505)
    # L2 register, driver and service cores + L3 task (STARK-0601…0605, ADR-0022)
    "stark_subghz": 3,
    # The CC1101's SPI and GDO port. A port, but it uses stark_module's lease and SPI
    # device, so it is classed with its consumer rather than below stark_module.
    "stark_subghz_transport": 3,
    # The lab service (STARK-0701…0707, ADR-0023): L2 pad/measurement cores + L3 service, and its
    # one transport seam (pads, the shared I2C bus and the lab UART; SPI on a leased slot later). The
    # transport reads stark_module's table for its pin guard, so like the CC1101's it is L3.
    "stark_lab": 3,
    "stark_lab_transport": 3,
    # L2 pure cores (dissector/survey/wifi_svc, STARK-1001…1004) + the L3 service
    # task stark_wifi.c (STARK-1005, ADR-0028), which binds them to the transport.
    "stark_wifi": 3,
    # L2 pure management-frame builder dot11_mgmt.c (AKN-0001) + the esp_wifi port
    # wifi_attack_port.c; the offensive transmit path is unmodelled in the emulator.
    "stark_wifi_attack": 3,
    # The esp_wifi promiscuous port (STARK-1005, ADR-0027/0028): the only esp_wifi
    # caller, receive-only. A plain L1 hardware port (no stark_module lease).
    "stark_wifi_transport": 1,
    # L2 pure cores (ble_adv dissector, ble_svc, STARK-1002/1006) + the L3 service
    # task stark_ble.c (STARK-1006, ADR-0028/0029), which binds them to the transport.
    "stark_ble": 3,
    # The NimBLE observer port (STARK-1006, ADR-0029): the only NimBLE caller,
    # receive-only. A plain L1 hardware port.
    "stark_ble_transport": 1,
    # The LF lab module (STARK-1101…1104, ADR-0034/0035): L2 pure decoders and owner decision +
    # the L3 binding stark_lf.c, the module's one owner.
    "stark_lf": 3,
    # The backlight's idle policy and the service that applies it (STARK-1301/1302, ADR-0038).
    "stark_power": 3,
    # The USB-HID cores (STARK-1201…1205, ADR-0036) and the L3 binding stark_hid.c, the USB
    # stack's one owner.
    "stark_hid": 3,
    # USB firmware update (STARK-1502…1505, ADR-0040): the L2 image verifier and state machine,
    # then the L3 service and OTA adapter stark_fwupdate.c (STARK-1503, ADR-0041), the only
    # esp_ota caller.
    "stark_fwupdate": 3,
    # The LF module's wires: carrier, envelope and 1-Wire from the claimed lease, so classed
    # with its consumer like the CC1101's transport.
    "stark_lf_transport": 3,
    "stark_ui": 4,
    "stark_app": 4,
}
APP_LAYER = 5
ROOT = "main"

# Same-layer edges that are part of the design (ARCHITECTURE.md §10).
SIDEWAYS = {
    ("stark_input", "stark_event"),  # the input service publishes key events
    ("stark_app", "stark_ui"),  # the launcher is a stark_ui menu
    ("stark_diag", "stark_event"),  # event-drop counters + the sample event (STARK-0109)
    ("stark_storage", "stark_event"),  # state-change events (STARK-0201)
    ("stark_settings", "stark_event"),  # change events (STARK-0204)
    ("stark_ir", "stark_event"),  # capture / transmit events (STARK-0303)
    ("stark_nfc", "stark_event"),  # tag / module events (STARK-0403)
    ("stark_module", "stark_event"),  # table and capability changes (STARK-0502)
    ("stark_wifi", "stark_event"),  # radio up/down events (STARK-1005)
    ("stark_ble", "stark_event"),  # controller up/down events (STARK-1006)
    ("stark_subghz", "stark_event"),  # module events (STARK-0601)
    ("stark_subghz", "stark_module"),  # claims the slot that declares a radio (STARK-0601)
    ("stark_subghz", "stark_subghz_transport"),  # the chip's wires (STARK-0601)
    ("stark_subghz_transport", "stark_module"),  # the claimed lease and SPI device (STARK-0601)
    ("stark_lf", "stark_module"),  # claims the slot that declares LF125 (STARK-1104)
    ("stark_lf", "stark_lf_transport"),  # the module's wires (STARK-1104)
    ("stark_lf_transport", "stark_module"),  # the claimed lease (STARK-1104)
    ("stark_lab", "stark_event"),  # offer-change events (STARK-0701)
    ("stark_lab", "stark_module"),  # the module table decides which slot pins are on offer
    ("stark_lab", "stark_lab_transport"),  # the pads' wires (STARK-0701)
    ("stark_lab_transport", "stark_module"),  # the pin guard reads the table (STARK-0701)
    ("stark_power", "stark_event"),  # it filters key events (STARK-1302)
    ("stark_power", "stark_display"),  # it owns the backlight level (STARK-1302, ADR-0038)
    ("stark_power", "stark_input"),  # the key action names (STARK-1302)
    ("stark_power", "stark_settings"),  # brightness and "Screen off" (STARK-1302)
}

PURE = {"stark_err", "stark_gfx", "stark_onewire"}

KEYWORDS = {"SRCS", "SRC_DIRS", "EXCLUDE_SRCS", "INCLUDE_DIRS", "PRIV_INCLUDE_DIRS",
            "REQUIRES", "PRIV_REQUIRES", "LDFRAGMENTS", "REQUIRED_IDF_TARGETS",
            "EMBED_FILES", "EMBED_TXTFILES", "KCONFIG", "KCONFIG_PROJBUILD",
            "WHOLE_ARCHIVE"}


def parse_requires(cmake_text):
    """Every token after REQUIRES/PRIV_REQUIRES inside idf_component_register()."""
    text = re.sub(r"#[^\n]*", "", cmake_text)
    m = re.search(r"idf_component_register\s*\((.*?)\)", text, re.S)
    if not m:
        return None
    deps, mode = [], None
    for tok in m.group(1).split():
        tok = tok.strip('"')
        if tok in KEYWORDS:
            mode = tok if tok in ("REQUIRES", "PRIV_REQUIRES") else None
        elif mode and tok:
            deps.append(tok)
    return deps


# ESP-IDF's own components whose names happen to start with app_: platform, not our apps
# (STARK-1503: the OTA adapter requires app_update).
IDF_APP_NAMED = {"app_update", "app_trace"}


def layer_of(name):
    """Layer number, 'root', 'platform' or None (unclassified stark_*)."""
    if name == ROOT:
        return "root"
    if name in IDF_APP_NAMED:
        return "platform"
    if name.startswith("app_"):
        return APP_LAYER
    if name.startswith("stark_"):
        return LAYERS.get(name) if name != UNIVERSAL else "universal"
    return "platform"


def check_component(name, deps):
    errors = []
    own = layer_of(name)
    if own is None:
        return ["%s: unclassified component — add it to LAYERS in scripts/check_layers.py "
                "and ARCHITECTURE.md §10" % name]
    for dep in deps:
        dl = layer_of(dep)
        if own == "root" or dep == UNIVERSAL:
            continue
        if dl == "platform":
            if name in PURE:
                errors.append("%s -> %s: a pure component may not require a platform "
                              "component" % (name, dep))
            continue
        if dl == APP_LAYER:
            errors.append("%s -> %s: only main may require an app" % (name, dep))
            continue
        if dl is None:
            errors.append("%s -> %s: unclassified component" % (name, dep))
            continue
        if own == "universal":
            errors.append("%s -> %s: stark_err may not depend on anything" % (name, dep))
        elif dl < own or (name, dep) in SIDEWAYS:
            continue
        elif dl == own:
            errors.append("%s -> %s: sideways L%d dependency not in the allowlist"
                          % (name, dep, own))
        else:
            errors.append("%s -> %s: upward dependency (L%d -> L%d)" % (name, dep, own, dl))
    return errors


# Who may put a device on SPI2 (ARCHITECTURE.md §8): the panel and microSD go
# through esp_lcd and sdspi; only these files call the driver directly: a claimed
# module's device (STARK-0503) and the kit's RC522 NFC reader (STARK-1603, ADR-0045).
SPI_USERS = {"components/stark_module/stark_module_spi.c",
             "components/stark_nfc_transport/nfc_transport_spi.c"}


def check_spi_users(root):
    errors = []
    for pattern in ("components/**/*.c", "apps/**/*.c", "main/*.c"):
        for path in sorted(root.glob(pattern)):
            rel = path.relative_to(root).as_posix()
            if rel not in SPI_USERS and re.search(r"\bspi_(device_|bus_add_device)",
                                                  path.read_text()):
                errors.append("%s: SPI2 devices go through stark_module (ARCHITECTURE.md §8)" % rel)
    return errors


def main(argv=None):
    ap = argparse.ArgumentParser(description="Check component layer rules.")
    ap.add_argument("--root", default=Path(__file__).resolve().parent.parent, type=Path)
    args = ap.parse_args(argv)

    cmakes = sorted(args.root.glob("components/*/CMakeLists.txt")) + \
        sorted(args.root.glob("apps/*/CMakeLists.txt")) + [args.root / "main/CMakeLists.txt"]
    errors, checked = [], 0
    for cmake in cmakes:
        name = cmake.parent.name
        deps = parse_requires(cmake.read_text())
        if deps is None:
            errors.append("%s: no idf_component_register() found" % cmake)
            continue
        checked += 1
        errors += ["%s: %s" % (cmake.relative_to(args.root), e)
                   for e in check_component(name, deps)]
    errors += check_spi_users(args.root)
    for e in errors:
        print("ERROR: " + e, file=sys.stderr)
    if errors:
        return 1
    print("OK: %d components respect the layer rules (ARCHITECTURE.md §2, §10)." % checked)
    return 0


if __name__ == "__main__":
    sys.exit(main())
