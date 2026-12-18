#!/usr/bin/env python3
"""
check_layers.py — enforce the component layer rules (ARCHITECTURE.md §2, §10).

Parses the REQUIRES / PRIV_REQUIRES lists of every idf_component_register()
in components/*/, apps/*/ and main/, and fails on any dependency the layer
table below does not allow. Standard library only; AKN-0100.

Rules (ARCHITECTURE.md §10 documents the same table):
  * a component may require a strictly lower layer, `akn_err` (universal),
    a platform component (anything not akn_* / app_*), or an edge on the
    explicit SIDEWAYS allowlist;
  * PURE components (all-pure L2, and akn_err) may require no platform
    component;
  * only `main` (the composition root) may require an app_*; apps never
    require each other;
  * every akn_* component must appear in LAYERS — a new component fails as
    "unclassified" until its layer is decided and written down here and in
    ARCHITECTURE.md §10, in the same change.

Usage:  scripts/check_layers.py [--root DIR]
"""
import argparse
import re
import sys
from pathlib import Path

UNIVERSAL = "akn_err"

LAYERS = {
    "akn_board": 0,
    "akn_hal": 1,
    "akn_log": 1,
    "akn_storage_medium": 1,  # hardware port (ADR-0018 §2)
    "akn_nfc_transport": 1,  # the PN532's I2C port (ADR-0020 §2), the RC522's SPI port (ADR-0045)
    "akn_module_transport": 1,  # ID EEPROMs' I2C port (ADR-0021 §6)
    "akn_usb_transport": 1,  # the native USB port, esp_tinyusb (ADR-0036, AKN-1204)
    "akn_usb_msc": 1,  # the fwstage volume as one USB MSC interface (ADR-0042, AKN-1504)
    "akn_gfx": 2,
    # The 1-Wire protocol core (AKN-1103, ADR-0034): all-pure until AKN-1105.
    "akn_onewire": 2,
    "akn_event": 3,  # L2 core + L3 port
    "akn_input": 3,  # L2 core + L3 service
    "akn_display": 3,
    "akn_buzzer": 3,
    "akn_diag": 3,
    "akn_storage": 3,  # L2 core + L3 task
    "akn_settings": 3,  # L2 core + L3 NVS port
    "akn_ir": 3,  # L2 codec core + L3 RMT port (AKN-0301…0304)
    "akn_nfc": 3,  # L2 NFC core + L3 PN532 task (AKN-0401…0405)
    "akn_module": 3,  # L2 descriptor and discovery core + L3 task (AKN-0501…0505)
    # L2 register, driver and service cores + L3 task (AKN-0601…0605, ADR-0022)
    "akn_subghz": 3,
    # The CC1101's SPI and GDO port. A port, but it uses akn_module's lease and SPI
    # device, so it is classed with its consumer rather than below akn_module.
    "akn_subghz_transport": 3,
    # The lab service (AKN-0701…0707, ADR-0023): L2 pad/measurement cores + L3 service, and its
    # one transport seam (pads, the shared I2C bus and the lab UART; SPI on a leased slot later). The
    # transport reads akn_module's table for its pin guard, so like the CC1101's it is L3.
    "akn_lab": 3,
    "akn_lab_transport": 3,
    # L2 pure cores (dissector/survey/wifi_svc, AKN-1001…1004) + the L3 service
    # task akn_wifi.c (AKN-1005, ADR-0028), which binds them to the transport.
    "akn_wifi": 3,
    # L2 pure management-frame builder dot11_mgmt.c (AKN-0001) + the esp_wifi port
    # wifi_attack_port.c; the offensive transmit path is unmodelled in the emulator.
    "akn_wifi_attack": 3,
    # The esp_wifi promiscuous port (AKN-1005, ADR-0027/0028): the only esp_wifi
    # caller, receive-only. A plain L1 hardware port (no akn_module lease).
    "akn_wifi_transport": 1,
    # L2 pure cores (ble_adv dissector, ble_svc, AKN-1002/1006) + the L3 service
    # task akn_ble.c (AKN-1006, ADR-0028/0029), which binds them to the transport.
    "akn_ble": 3,
    # The NimBLE observer port (AKN-1006, ADR-0029): the only NimBLE receive
    # caller, receive-only. A plain L1 hardware port.
    "akn_ble_transport": 1,
    # L2 pure BLE advertising builders and policy/arbiter + the NimBLE
    # non-connectable advertising port (AKN-0010, ADR-0053).
    "akn_ble_attack": 3,
    # L2 pure GATT formatting/model/state-machine core + the NimBLE GATT
    # client port (AKN-0012, ADR-0062).
    "akn_ble_gatt": 3,
    # L2 pure network cores (subnet/sweep/port-scan, DNS codec, connection and
    # operation state machines, formatting, report) + the L3 station/lwIP port
    # (AKN-0016, ADR-0065).
    "akn_net_toolkit": 3,
    # L2 pure raw-L2 codecs (802.11 data frame builder/parser, ARP codec,
    # poison/restore/forward controller) + the L3 unassociated-STA TX/RX port
    # (AKN-0022, ADR-0071).
    "akn_net_attack": 3,
    # L1 all-pure ESP-NOW helper-node protocol v1 (AKN-0029, ADR-0076): frame
    # codec, message encoders/decoders, CRC16; used by the separate node/ firmware.
    "akn_node_proto": 1,
    # L2 pure main-side Node Link core (node table, tx queue/seq/retry matching,
    # discovery and command state machines) + the L3 ESP-NOW port (only esp_now_*
    # caller in the main firmware, unassociated WIFI_MODE_STA, AKN-0030, ADR-0077).
    "akn_node_link": 3,
    # L2 pure HTTP/1.1 core + bounded connection loop and the L3 WPA2-PSK softAP
    # + lwIP TCP port for the Web UI (AKN-0037, ADR-0085).
    "akn_webui": 3,
    # Shared pure read-only record helpers (whitelist + saved-survey parser) used
    # by the Web UI and the Serial CLI (AKN-0039, ADR-0087). Reuses akn_wifi's
    # pure survey log parser over an allowlisted sideways edge, so it is L3.
    "akn_records": 3,
    # Pure line-based Serial CLI core + thin USB-Serial/JTAG port (AKN-0039,
    # ADR-0087): read-only commands over akn_diag/akn_storage/akn_records.
    "akn_cli": 3,
    # The LF lab module (AKN-1101…1104, ADR-0034/0035): L2 pure decoders and owner decision +
    # the L3 binding akn_lf.c, the module's one owner.
    "akn_lf": 3,
    # The backlight's idle policy and the service that applies it (AKN-1301/1302, ADR-0038).
    "akn_power": 3,
    # The USB-HID cores (AKN-1201…1205, ADR-0036) and the L3 binding akn_hid.c, the USB
    # stack's one owner.
    "akn_hid": 3,
    # USB firmware update (AKN-1502…1505, ADR-0040): the L2 image verifier and state machine,
    # then the L3 service and OTA adapter akn_fwupdate.c (AKN-1503, ADR-0041), the only
    # esp_ota caller.
    "akn_fwupdate": 3,
    # The LF module's wires: carrier, envelope and 1-Wire from the claimed lease, so classed
    # with its consumer like the CC1101's transport.
    "akn_lf_transport": 3,
    "akn_ui": 4,
    "akn_app": 4,
}
APP_LAYER = 5
ROOT = "main"

# Same-layer edges that are part of the design (ARCHITECTURE.md §10).
SIDEWAYS = {
    ("akn_input", "akn_event"),  # the input service publishes key events
    ("akn_app", "akn_ui"),  # the launcher is a akn_ui menu
    ("akn_diag", "akn_event"),  # event-drop counters + the sample event (AKN-0109)
    ("akn_diag", "akn_fwupdate"),  # running app slot for the system monitor (AKN-0018)
    ("akn_storage", "akn_event"),  # state-change events (AKN-0201)
    ("akn_settings", "akn_event"),  # change events (AKN-0204)
    ("akn_ir", "akn_event"),  # capture / transmit events (AKN-0303)
    ("akn_nfc", "akn_event"),  # tag / module events (AKN-0403)
    ("akn_module", "akn_event"),  # table and capability changes (AKN-0502)
    ("akn_wifi", "akn_event"),  # radio up/down events (AKN-1005)
    ("akn_ble", "akn_event"),  # controller up/down events (AKN-1006)
    ("akn_subghz", "akn_event"),  # module events (AKN-0601)
    ("akn_subghz", "akn_module"),  # claims the slot that declares a radio (AKN-0601)
    ("akn_subghz", "akn_subghz_transport"),  # the chip's wires (AKN-0601)
    ("akn_subghz_transport", "akn_module"),  # the claimed lease and SPI device (AKN-0601)
    ("akn_lf", "akn_module"),  # claims the slot that declares LF125 (AKN-1104)
    ("akn_lf", "akn_lf_transport"),  # the module's wires (AKN-1104)
    ("akn_lf_transport", "akn_module"),  # the claimed lease (AKN-1104)
    ("akn_lab", "akn_event"),  # offer-change events (AKN-0701)
    ("akn_lab", "akn_module"),  # the module table decides which slot pins are on offer
    ("akn_lab", "akn_lab_transport"),  # the pads' wires (AKN-0701)
    ("akn_lab_transport", "akn_module"),  # the pin guard reads the table (AKN-0701)
    ("akn_power", "akn_event"),  # it filters key events (AKN-1302)
    ("akn_power", "akn_display"),  # it owns the backlight level (AKN-1302, ADR-0038)
    ("akn_power", "akn_input"),  # the key action names (AKN-1302)
    ("akn_power", "akn_settings"),  # brightness and "Screen off" (AKN-1302)
    ("akn_webui", "akn_storage"),  # read-only /files and /file hooks in the Web UI port (AKN-0038)
    ("akn_webui", "akn_wifi"),     # parses the last saved survey file for the dashboard (AKN-0038)
    ("akn_webui", "akn_diag"),     # dashboard diagnostics summary in the Web UI port (AKN-0038)
    ("akn_webui", "akn_records"),  # shared whitelist + saved-survey helper (AKN-0039)
    ("akn_records", "akn_wifi"),   # reuses the pure survey log/security parsers (AKN-0039)
    ("akn_cli", "akn_records"),    # shared whitelist + saved-survey helper (AKN-0039)
    ("akn_cli", "akn_storage"),    # read-only ls/cat hooks in the CLI services (AKN-0039)
    ("akn_cli", "akn_wifi"),       # newest survey file name + parser headers (AKN-0039)
    ("akn_cli", "akn_diag"),       # info/status/selftest summary hooks (AKN-0039)
}

PURE = {"akn_err", "akn_gfx", "akn_onewire", "akn_node_proto"}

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
# (AKN-1503: the OTA adapter requires app_update).
IDF_APP_NAMED = {"app_update", "app_trace"}


def layer_of(name):
    """Layer number, 'root', 'platform' or None (unclassified akn_*)."""
    if name == ROOT:
        return "root"
    if name in IDF_APP_NAMED:
        return "platform"
    if name.startswith("app_"):
        return APP_LAYER
    if name.startswith("akn_"):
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
            errors.append("%s -> %s: akn_err may not depend on anything" % (name, dep))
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
# module's device (AKN-0503) and the kit's RC522 NFC reader (AKN-1603, ADR-0045).
SPI_USERS = {"components/akn_module/akn_module_spi.c",
             "components/akn_nfc_transport/nfc_transport_spi.c"}


def check_spi_users(root):
    errors = []
    for pattern in ("components/**/*.c", "apps/**/*.c", "main/*.c"):
        for path in sorted(root.glob(pattern)):
            rel = path.relative_to(root).as_posix()
            if rel not in SPI_USERS and re.search(r"\bspi_(device_|bus_add_device)",
                                                  path.read_text()):
                errors.append("%s: SPI2 devices go through akn_module (ARCHITECTURE.md §8)" % rel)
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
