#!/usr/bin/env python3
"""
check_radio_rx.py — the Wi-Fi/BLE radios are receive-only by construction (ROADMAP V2 Wi-Fi/BLE
exit 4, ADR-0027 decision 3, docs/SECURITY_SCOPE.md §3). STARK-1009.

Scans every C source and header under components/, apps/ and main/ (comments and string literals
removed first, so a comment that says "no deauth" is not a finding) and fails when:

  * a radio API call (`esp_wifi_*`, `esp_now_*`, `ble_gap_*`, `ble_gattc_*`, `ble_gatts_*`,
    `esp_ble_*`, `esp_bt_*`) is not on the ALLOWED list — the receive-only set the two
    transports use today;
  * an allowed call appears outside its transport (Wi-Fi calls only in
    components/stark_wifi_transport, BLE calls only in components/stark_ble_transport);
  * a FORBIDDEN identifier appears anywhere: a transmit, inject, advertise, connect or
    station/AP-mode primitive (`esp_wifi_80211_tx`, `ble_gap_adv_*`, `WIFI_MODE_AP`, …), or an
    identifier that pairs a sending verb with deauthentication, disassociation, beacons or probes
    (`send_deauth`, `beacon_spam`, …) or names jamming or an evil portal. The dissector's
    classification constants (`DOT11_MGMT_DEAUTH`: a received frame's subtype) are not findings;
  * a transport's public header declares a function whose name says it sends;
  * the BLE scan is not passive (`params.passive = 1`) or the Wi-Fi radio is not left in
    `WIFI_MODE_NULL` (no station, no access point, so no probe request or association).

A new radio call is a deliberate change: add it to ALLOWED here, with the reason, in the same
change as the ADR that permits it. Standard library only.

Usage:  scripts/check_radio_rx.py [--root DIR]
"""
import argparse
import re
import sys
from pathlib import Path

WIFI_DIR = "components/stark_wifi_transport"
BLE_DIR = "components/stark_ble_transport"

# The receive-only call set (STARK-1005, STARK-1006). Each entry: name -> directory it may live in.
ALLOWED = {
    "esp_wifi_init": WIFI_DIR,
    "esp_wifi_deinit": WIFI_DIR,
    "esp_wifi_set_storage": WIFI_DIR,  # RAM only: nothing is written to NVS
    "esp_wifi_set_mode": WIFI_DIR,  # WIFI_MODE_NULL only (checked below)
    "esp_wifi_start": WIFI_DIR,
    "esp_wifi_stop": WIFI_DIR,
    "esp_wifi_set_channel": WIFI_DIR,  # the receiver's channel hop
    "esp_wifi_set_promiscuous": WIFI_DIR,
    "esp_wifi_set_promiscuous_rx_cb": WIFI_DIR,
    "esp_wifi_set_promiscuous_filter": WIFI_DIR,
    "ble_gap_disc": BLE_DIR,  # passive discovery (checked below)
    "ble_gap_disc_cancel": BLE_DIR,
}

RADIO_CALL = re.compile(
    r"\b((?:esp_wifi|esp_now|ble_gap|ble_gattc|ble_gatts|esp_ble|esp_bt)_[A-Za-z0-9_]+)\s*\("
)

FORBIDDEN = re.compile(
    r"\b("
    r"esp_wifi_80211_tx|esp_wifi_connect|esp_wifi_scan_start|esp_wifi_set_config|"
    r"esp_now_[A-Za-z0-9_]+|"
    r"ble_gap_adv_[A-Za-z0-9_]+|ble_gap_ext_adv_[A-Za-z0-9_]+|ble_gap_connect|"
    r"ble_gap_ext_connect|ble_gattc_[A-Za-z0-9_]+|ble_gatts_[A-Za-z0-9_]+|"
    r"WIFI_MODE_AP|WIFI_MODE_STA|WIFI_MODE_APSTA|WIFI_MODE_NAN|"
    r"[A-Za-z0-9_]*(?:jammer|jamming|beacon_spam|beacon_flood|evil_portal)[A-Za-z0-9_]*|"
    r"[A-Za-z0-9_]*(?:send|tx|inject|forge|spam|flood|attack)_?(?:deauth|disassoc|beacon|probe)"
    r"[A-Za-z0-9_]*|"
    r"[A-Za-z0-9_]*(?:deauth|disassoc|beacon|probe)_?(?:send|tx|inject|forge|spam|flood|attack)"
    r"[A-Za-z0-9_]*"
    r")\b",
    re.IGNORECASE,
)

SEND_NAME = re.compile(r"\b(stark_(?:wifi|ble)_transport_[A-Za-z0-9_]*(?:tx|send|inject|transmit|"
                       r"adv|beacon|write)[A-Za-z0-9_]*)\s*\(")

COMMENT_OR_STRING = re.compile(
    r"//[^\n]*|/\*.*?\*/|\"(?:\\.|[^\"\\])*\"|'(?:\\.|[^'\\])*'", re.DOTALL
)


def strip(text):
    """Blank comments and string/char literals, keeping line numbers."""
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


def check(root):
    """Return a list of findings (strings); empty means the tree is receive-only."""
    findings = []
    for path in sources(root):
        rel = path.relative_to(root).as_posix()
        code = strip(path.read_text(encoding="utf-8", errors="replace"))
        for m in FORBIDDEN.finditer(code):
            findings.append(f"{rel}:{line_of(code, m.start())}: forbidden radio identifier "
                            f"'{m.group(1)}'")
        for m in RADIO_CALL.finditer(code):
            name = m.group(1)
            where = f"{rel}:{line_of(code, m.start())}"
            if FORBIDDEN.fullmatch(name):
                continue  # already reported
            home = ALLOWED.get(name)
            if home is None:
                findings.append(f"{where}: radio call '{name}' is not on the receive-only list")
            elif not rel.startswith(home + "/"):
                findings.append(f"{where}: radio call '{name}' outside {home}")
        if rel.startswith((WIFI_DIR + "/include/", BLE_DIR + "/include/")):
            for m in SEND_NAME.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: transport API "
                                f"'{m.group(1)}' names a send path")

    wifi = root / WIFI_DIR / "wifi_transport.c"
    ble = root / BLE_DIR / "ble_transport.c"
    if wifi.is_file():
        code = strip(wifi.read_text(encoding="utf-8"))
        modes = re.findall(r"esp_wifi_set_mode\s*\(\s*([A-Za-z0-9_]+)\s*\)", code)
        if not modes or any(m != "WIFI_MODE_NULL" for m in modes):
            findings.append(f"{WIFI_DIR}/wifi_transport.c: esp_wifi_set_mode must be "
                            f"WIFI_MODE_NULL only (found {modes or 'none'})")
    else:
        findings.append(f"{WIFI_DIR}/wifi_transport.c: missing")
    if ble.is_file():
        code = strip(ble.read_text(encoding="utf-8"))
        if not re.search(r"\.passive\s*=\s*1\s*;", code):
            findings.append(f"{BLE_DIR}/ble_transport.c: the discovery is not passive "
                            f"(params.passive = 1)")
        if re.search(r"\.passive\s*=\s*0\s*;", code):
            findings.append(f"{BLE_DIR}/ble_transport.c: an active discovery (passive = 0)")
    else:
        findings.append(f"{BLE_DIR}/ble_transport.c: missing")
    return findings


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = ap.parse_args(argv)
    findings = check(Path(args.root))
    if findings:
        print("The radios must stay receive-only (ADR-0027 decision 3, SECURITY_SCOPE §3):",
              file=sys.stderr)
        for f in findings:
            print("  " + f, file=sys.stderr)
        return 1
    print(f"OK: receive-only radio API ({len(ALLOWED)} allowed calls, each in its transport).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
