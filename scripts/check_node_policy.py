#!/usr/bin/env python3
"""
check_node_policy.py — radio policy for the separate ESP32-C3 ESP-NOW helper node
(AKN-0029, ADR-0076, docs/node-protocol.md).

The node is its own ESP-IDF project under node/, so the AKN main firmware's
check_radio_policy.py does not scan it (it only scans components/, apps/, main/).
This script locks the node down instead:

  * Wi-Fi radio calls (`esp_wifi_*`) live in node/components/akn_node/node_radio.c
    and nowhere else; `esp_wifi_set_mode` is called with `WIFI_MODE_STA` only (an
    unassociated station: the esp_wifi_80211_tx precondition, ADR-0069), and no
    other mode (AP/APSTA/NULL) appears in node/.
  * The node never connects: `esp_wifi_connect` is forbidden everywhere.
  * BLE (AKN-0031, ADR-0078): NimBLE calls (`ble_gap_*`, `ble_hs_*`,
    `nimble_port_*`, `ble_gatt*`) live only in node_ble.c; observer +
    broadcaster only: connect/central/peripheral/GATT calls and connectable or
    scannable advertising modes are forbidden, and the scan is passive.
  * node/sdkconfig.defaults enables NimBLE with OBSERVER+BROADCASTER=y and
    CENTRAL+PERIPHERAL=n.
  * ESP-NOW calls (`esp_now_*`) live in node/components/akn_node/node_espnow.c and
    nowhere else. ESP-NOW is plain/unencrypted here (no session); lab use only.
  * Network-stack calls (`esp_netif_*`, `esp_ping_*`, `esp_eth_*`) are refused in
    the node; it has no IP stack and no TCP/UDP path.
  * Passive PMKID capture (AKN-0032, ADR-0079): promiscuous RX calls stay inside
    node_radio.c (management+data+control filter, symmetric enable/disable);
    eapol_core/wpa22000 calls live only in node_pmkid.c and it never sends
    802.11 frames (no deauth/beacon/tx) - the capture is passive.
  * The pure protocol component `components/akn_node_proto` stays pure: no ESP-IDF
    header and no radio call.
  * node/CMakeLists.txt enforces the target (IDF_TARGET must be esp32c3).

Standard library only.

Usage:  scripts/check_node_policy.py [--root DIR]
"""
import argparse
import re
import sys
from pathlib import Path

NODE_DIR = "node"
RADIO_FILE = "node/components/akn_node/node_radio.c"
ESPNOW_FILE = "node/components/akn_node/node_espnow.c"
BLE_FILE = "node/components/akn_node/node_ble.c"
PMKID_FILE = "node/components/akn_node/node_pmkid.c"
NODE_COMPONENT_CMAKE = "node/components/akn_node/CMakeLists.txt"
SDKCONFIG_FILE = "node/sdkconfig.defaults"
NODE_CMAKE = "node/CMakeLists.txt"
PROTO_DIR = "components/akn_node_proto"

RADIO_CALL = re.compile(r"\b(esp_wifi_[a-z0-9_]+|esp_now_[a-z0-9_]+|"
                        r"esp_netif_[a-z0-9_]+|esp_ping_[a-z0-9_]+|esp_eth_[a-z0-9_]+)\b")
IDF_HEADER = re.compile(r'#\s*include\s*[<"](esp_[a-z0-9_/]+\.h|freertos/[a-z0-9_/]+\.h|'
                        r'nvs\.h|nvs_flash\.h)')
FORBIDDEN_MODE = re.compile(r"\bWIFI_MODE_(AP|APSTA|NULL)\b")
BLE_CALL = re.compile(r"\b(ble_gap_[a-z0-9_]+|ble_hs_[a-z0-9_]+|nimble_port_[a-z0-9_]+|"
                      r"ble_gatt[cs]_[a-z0-9_]+)\b")
FORBIDDEN_BLE_CALL = re.compile(r"\b(ble_gap_connect[a-z0-9_]*|ble_gap_conn_[a-z0-9_]+|"
                                r"ble_gap_security_[a-z0-9_]+|ble_gap_pair[a-z0-9_]*|"
                                r"ble_gatt[cs]_[a-z0-9_]+)\b")
FORBIDDEN_BLE_TOKEN = re.compile(r"\b(BLE_GAP_CONN_MODE_(UND|DIR)|BLE_GAP_DISC_MODE_(GEN|LTD))\b")
EAPOL_CALL = re.compile(r"\b(eapol_parse_frame|eapol_handshake_[a-z0-9_]+|eapol_msg_str|"
                        r"wpa22000_format_[a-z0-9_]+)\b")
PMKID_FORBIDDEN_TX = re.compile(r"\b(node_radio_send_deauth|node_radio_send_beacon|"
                                r"node_radio_tx_frame)\b")


def strip(text):
    """Remove C comments (line and block) so prose never triggers a finding."""
    text = re.sub(r"/\*.*?\*/", lambda m: "\n" * m.group(0).count("\n"), text, flags=re.S)
    return re.sub(r"//[^\n]*", "", text)


def line_of(text, offset):
    return text.count("\n", 0, offset) + 1


def node_sources(root):
    base = root / NODE_DIR
    if not base.is_dir():
        return
    for path in sorted(base.rglob("*")):
        if path.suffix in (".c", ".h") and path.is_file():
            yield path


def check(root):
    findings = []
    radio = root / RADIO_FILE
    espnow = root / ESPNOW_FILE

    for path in node_sources(root):
        rel = path.relative_to(root).as_posix()
        code = strip(path.read_text(encoding="utf-8"))
        for m in RADIO_CALL.finditer(code):
            name = m.group(1)
            where = f"{rel}:{line_of(code, m.start())}"
            if name == "esp_wifi_connect":
                findings.append(f"{where}: esp_wifi_connect is forbidden in the node "
                                f"(the radio never connects)")
            elif name.startswith("esp_wifi_"):
                if rel != RADIO_FILE:
                    findings.append(f"{where}: Wi-Fi call '{name}' outside {RADIO_FILE}")
            elif name.startswith("esp_now_"):
                if rel != ESPNOW_FILE:
                    findings.append(f"{where}: ESP-NOW call '{name}' outside {ESPNOW_FILE}")
            else:
                findings.append(f"{where}: network-stack call '{name}' is not allowed in "
                                f"the node (no IP stack)")

    if not radio.is_file():
        findings.append(f"{RADIO_FILE}: missing")
    else:
        code = strip(radio.read_text(encoding="utf-8"))
        call_modes = re.findall(
            r"esp_wifi_set_mode\s*\(\s*([A-Za-z0-9_]+)\s*\)", code)
        if not call_modes or any(m != "WIFI_MODE_STA" for m in call_modes):
            findings.append(f"{RADIO_FILE}: esp_wifi_set_mode must be WIFI_MODE_STA only "
                            f"(found {call_modes or 'none'})")
        if "esp_wifi_start" not in code:
            findings.append(f"{RADIO_FILE}: missing esp_wifi_start (the unassociated STA "
                            f"must be started for raw 802.11 TX)")
        if not re.search(r"esp_wifi_set_promiscuous\s*\(\s*true\s*\)", code):
            findings.append(f"{RADIO_FILE}: missing esp_wifi_set_promiscuous(true) "
                            f"(passive PMKID capture)")
        if not re.search(r"esp_wifi_set_promiscuous\s*\(\s*false\s*\)", code):
            findings.append(f"{RADIO_FILE}: missing esp_wifi_set_promiscuous(false) "
                            f"(symmetric RX close)")
        if "esp_wifi_set_promiscuous_filter" not in code:
            findings.append(f"{RADIO_FILE}: missing esp_wifi_set_promiscuous_filter")
        if "esp_wifi_set_promiscuous_rx_cb" not in code:
            findings.append(f"{RADIO_FILE}: missing esp_wifi_set_promiscuous_rx_cb")
        for mask in ("WIFI_PROMIS_FILTER_MASK_MGMT", "WIFI_PROMIS_FILTER_MASK_DATA",
                     "WIFI_PROMIS_FILTER_MASK_CTRL"):
            if mask not in code:
                findings.append(f"{RADIO_FILE}: promiscuous filter missing {mask}")

    if not espnow.is_file():
        findings.append(f"{ESPNOW_FILE}: missing")
    else:
        code = strip(espnow.read_text(encoding="utf-8"))
        if "esp_now_init" not in code:
            findings.append(f"{ESPNOW_FILE}: missing esp_now_init")
        if "esp_now_add_peer" not in code:
            findings.append(f"{ESPNOW_FILE}: missing esp_now_add_peer (broadcast peer)")

    ble = root / BLE_FILE
    for path in node_sources(root):
        rel = path.relative_to(root).as_posix()
        code = strip(path.read_text(encoding="utf-8"))
        for m in FORBIDDEN_BLE_CALL.finditer(code):
            findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(1)}' is forbidden "
                            f"in the node (observer+broadcaster only, never connect)")
        for m in FORBIDDEN_BLE_TOKEN.finditer(code):
            findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(0)}' is forbidden "
                            f"in the node (non-connectable, non-discoverable BLE only)")
        for m in BLE_CALL.finditer(code):
            if rel != BLE_FILE and not FORBIDDEN_BLE_CALL.match(m.group(1)):
                findings.append(f"{rel}:{line_of(code, m.start())}: NimBLE call '{m.group(1)}' "
                                f"outside {BLE_FILE}")

    pmkid = root / PMKID_FILE
    if not pmkid.is_file():
        findings.append(f"{PMKID_FILE}: missing")
    else:
        code = strip(pmkid.read_text(encoding="utf-8"))
        if "eapol_parse_frame" not in code:
            findings.append(f"{PMKID_FILE}: missing eapol_parse_frame")
        if "wpa22000_format_pmkid" not in code:
            findings.append(f"{PMKID_FILE}: missing wpa22000_format_pmkid")
        if "wpa22000_format_eapol" not in code:
            findings.append(f"{PMKID_FILE}: missing wpa22000_format_eapol")
        for m in PMKID_FORBIDDEN_TX.finditer(code):
            findings.append(f"{PMKID_FILE}:{line_of(code, m.start())}: '{m.group(1)}' is "
                            f"forbidden in node_pmkid.c (passive capture: no 802.11 TX)")
    for path in node_sources(root):
        rel = path.relative_to(root).as_posix()
        code = strip(path.read_text(encoding="utf-8"))
        for m in EAPOL_CALL.finditer(code):
            if rel != PMKID_FILE:
                findings.append(f"{rel}:{line_of(code, m.start())}: EAPOL/22000 call "
                                f"'{m.group(1)}' outside {PMKID_FILE}")

    if not ble.is_file():
        findings.append(f"{BLE_FILE}: missing")
    else:
        code = strip(ble.read_text(encoding="utf-8"))
        if not re.search(r"\bble_gap_disc\s*\(", code):
            findings.append(f"{BLE_FILE}: missing ble_gap_disc (passive observer scan)")
        if not re.search(r"\bpassive\s*=\s*1\b", code):
            findings.append(f"{BLE_FILE}: passive scan not enforced (passive = 1)")
        if not re.search(r"\bble_gap_adv_start\s*\(", code):
            findings.append(f"{BLE_FILE}: missing ble_gap_adv_start (broadcaster)")
        if not re.search(r"\bble_gap_adv_stop\s*\(", code):
            findings.append(f"{BLE_FILE}: missing ble_gap_adv_stop")

    sdk = root / SDKCONFIG_FILE
    if not sdk.is_file():
        findings.append(f"{SDKCONFIG_FILE}: missing")
    else:
        cfg = {}
        for line in sdk.read_text(encoding="utf-8").splitlines():
            m = re.match(r"^(CONFIG_BT_[A-Z0-9_]+)=(y|n)\s*$", line.strip())
            if m:
                cfg[m.group(1)] = m.group(2)
        want = {
            "CONFIG_BT_ENABLED": "y",
            "CONFIG_BT_NIMBLE_ENABLED": "y",
            "CONFIG_BT_NIMBLE_ROLE_OBSERVER": "y",
            "CONFIG_BT_NIMBLE_ROLE_BROADCASTER": "y",
            "CONFIG_BT_NIMBLE_ROLE_CENTRAL": "n",
            "CONFIG_BT_NIMBLE_ROLE_PERIPHERAL": "n",
        }
        for key, val in want.items():
            if cfg.get(key) != val:
                findings.append(f"{SDKCONFIG_FILE}: {key} must be {val} "
                                f"(found {cfg.get(key, 'unset')})")

    # No non-STA mode token anywhere in node/.
    for path in node_sources(root):
        rel = path.relative_to(root).as_posix()
        code = strip(path.read_text(encoding="utf-8"))
        for m in FORBIDDEN_MODE.finditer(code):
            findings.append(f"{rel}:{line_of(code, m.start())}: '{m.group(0)}' is forbidden "
                            f"in the node (WIFI_MODE_STA only)")

    # Pure protocol component: no ESP-IDF header, no radio call.
    proto = root / PROTO_DIR
    if not proto.is_dir():
        findings.append(f"{PROTO_DIR}: missing")
    else:
        for path in sorted(proto.rglob("*")):
            if path.suffix not in (".c", ".h") or not path.is_file():
                continue
            rel = path.relative_to(root).as_posix()
            code = strip(path.read_text(encoding="utf-8"))
            for m in IDF_HEADER.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: pure protocol includes "
                                f"an ESP-IDF header ('{m.group(1)}')")
            for m in RADIO_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: pure protocol makes a "
                                f"radio call ('{m.group(1)}')")

    node_cmake = root / NODE_COMPONENT_CMAKE
    if not node_cmake.is_file():
        findings.append(f"{NODE_COMPONENT_CMAKE}: missing")
    else:
        text = node_cmake.read_text(encoding="utf-8")
        for src in ("eapol_core.c", "wpa22000.c"):
            if src not in text:
                findings.append(f"{NODE_COMPONENT_CMAKE}: missing pure source {src}")

    # The node project is ESP32-C3 only, enforced in CMake.
    cmake = root / NODE_CMAKE
    if not cmake.is_file():
        findings.append(f"{NODE_CMAKE}: missing")
    else:
        text = cmake.read_text(encoding="utf-8")
        if "IDF_TARGET" not in text or "esp32c3" not in text or "FATAL_ERROR" not in text:
            findings.append(f"{NODE_CMAKE}: missing the IDF_TARGET=esp32c3 guard "
                            f"(FATAL_ERROR)")
    return findings


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = ap.parse_args(argv)
    findings = check(Path(args.root))
    if findings:
        print("Node radio policy violated (AKN-0029, ADR-0076):", file=sys.stderr)
        for f in findings:
            print("  " + f, file=sys.stderr)
        return 1
    print("OK: node radio policy (esp_wifi_* only in node_radio.c, "
          "esp_now_* only in node_espnow.c, NimBLE only in node_ble.c, "
          "esp_wifi_set_mode=WIFI_MODE_STA only, no esp_wifi_connect, no IP stack, "
          "akn_node_proto pure, BLE observer+broadcaster only, promiscuous "
          "MGMT|DATA|CTRL RX in node_radio.c only, passive PMKID in node_pmkid.c, "
          "esp32c3 guard).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
