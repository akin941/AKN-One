#!/usr/bin/env python3
"""
check_radio_policy.py — the AKN ONE V1 radio policy: receive-only transports, TX only in
attack ports (AKN-0001 AC 4, docs/SECURITY_SCOPE.md §3, ADR-0049).

Replaces the previous "receive-only by construction" lock (check_radio_rx.py), which refused
every transmit primitive in the tree. The policy is:

  * Receive transports stay receive-only: components/akn_wifi_transport and
    components/akn_ble_transport may call only their receive-side call set; the BLE
    discovery stays passive (`params.passive = 1`) and the Wi-Fi transport stays in
    `WIFI_MODE_NULL` (a promiscuous receiver, no station and no access point).
  * Transmit-capable attack ports: components/akn_wifi_attack and components/akn_ble_attack
    may call the radio TX/control primitives on the TX_CALLS list, and only there. The raw
    802.11 transmit call (`esp_wifi_80211_tx`) and the BLE advertising/data/identity calls
    (`ble_gap_adv_*`, `ble_hs_*`, ADR-0053) are allowed in those attack ports alone;
    anywhere else they are findings.
  * Wi-Fi attack port modes (AKN-0025, ADR-0069): the raw-802.11 TX port
    `components/akn_wifi_attack/port/wifi_attack_port.c` must call `esp_wifi_set_mode`
    with `WIFI_MODE_STA` only (an unassociated station interface, never connecting,
    required by the `esp_wifi_80211_tx` precondition); the evil-twin port
    `components/akn_wifi_attack/port/wifi_ap_port.c` must call it with `WIFI_MODE_AP`
    only; the receive transport stays `WIFI_MODE_NULL` and the net toolkit port stays
    `WIFI_MODE_STA`.
  * The raw-L2 attack port (`components/akn_net_attack/port/`, AKN-0022, ADR-0071) is
    the only place allowed to call the raw data-frame TX/promiscuous RX set
    (esp_wifi_init/deinit/set_storage/set_mode/start/stop/set_channel/
    set_promiscuous*/80211_tx); it must stay in `WIFI_MODE_STA` as an unassociated
    station interface and its pure cores stay free of ESP-IDF headers and radio calls.
    Receive transports and the existing ports are unchanged.
  * The BLE GATT client port (`components/akn_ble_gatt/port/`, AKN-0012, ADR-0062) is the
    only place allowed to call the connection/GATT-client primitives: `ble_gap_connect`,
    `ble_gap_terminate`, `ble_gap_conn_cancel`, `ble_gap_disc*`, `ble_gattc_*` and the
    identity/host helpers that connection setup needs. The GATT component's pure core and
    every other component stay free of them; the receive transports stay unchanged.
  * The Node Link ESP-NOW port (`components/akn_node_link/port/`, AKN-0030,
    ADR-0077) is the only place allowed to call the ESP-NOW primitives
    (`esp_now_*`) and its shared Wi-Fi/start/channel calls (`esp_wifi_init/deinit/
    set_storage/set_mode/start/stop/set_channel`), and it must stay in
    `WIFI_MODE_STA` as an unassociated station interface (no connect). The
    component's pure core carries no ESP-IDF header and no radio call; every
    other component/app stays free of `esp_now_*`.
  * The Web UI port (`components/akn_webui/port/webui_port.c`, AKN-0037, ADR-0085) is
    the only place allowed to start that component's WPA2-PSK softAP: its shared Wi-Fi
    start/config calls (`esp_wifi_init/deinit/set_storage/set_mode/start/stop/
    set_config/ap_get_sta_list`, `esp_netif_init/create_default_wifi_ap/destroy`) are
    allowlisted for that file alone and pinned to `WIFI_MODE_AP`. The component's pure
    HTTP/server cores carry no ESP-IDF/lwIP/NVS header, no radio call and no socket call.
    lwIP BSD socket calls (`socket/bind/listen/accept/recv/recvfrom/send/sendto/
    setsockopt/getsockopt`) are allowed only in the net toolkit port, the evil-twin
    AP port and the Web UI port; anywhere else they are findings.
  * The Network Toolkit station port (`components/akn_net_toolkit/port/`, AKN-0016,
    ADR-0065) is the only place allowed to call the station/connection primitives:
    `esp_wifi_connect`/`esp_wifi_disconnect`/`esp_wifi_scan_start`, the shared Wi-Fi start
    and config calls in `WIFI_MODE_STA` only, `esp_netif_*` station/netif calls and
    `esp_ping_*` ICMP echo. It is also the only place allowed to call mbedTLS for the
    HTTP/TLS inspector (AKN-0017, ADR-0066): `mbedtls_ssl_*`, `mbedtls_x509_*`,
    `mbedtls_pk_*`, `mbedtls_ctr_drbg_*`, `mbedtls_entropy_*` and `psa_crypto_init`. The
    component's pure cores carry no ESP-IDF/lwIP/mbedTLS header and no radio/TLS call; the
    receive transports, `WIFI_MODE_NULL` rule and attack ports are unchanged.
  * Pure attack cores (an attack component outside its `port/` directory) must stay free of
    ESP-IDF headers and radio calls: they build bytes and nothing else.
  * The Serial CLI port (`components/akn_cli/port/cli_port.c`, AKN-0039, ADR-0087) is the
    only place allowed to call the USB-Serial/JTAG driver (`usb_serial_jtag_*`); the CLI's
    pure core (`cli_core.c`) carries no ESP-IDF header and no radio call, and no CLI source
    makes a radio call at all.
  * Frame builders with EAPOL/PMK/passphrase-class names are refused: a frame builder
    carries 802.11 fields, never key material.
  * Every radio call outside the lists is a finding; every unlisted call must be added here
    with the ADR that permits it in the same change.

Standard library only.

Usage:  scripts/check_radio_policy.py [--root DIR]
"""
import argparse
import re
import sys
from pathlib import Path

WIFI_RX = "components/akn_wifi_transport"
BLE_RX = "components/akn_ble_transport"
ATTACK_DIRS = ("components/akn_wifi_attack", "components/akn_ble_attack",
               "components/akn_net_attack")
GATT_DIR = "components/akn_ble_gatt"
GATT_PORT = GATT_DIR + "/port"
NET_TOOLKIT_DIR = "components/akn_net_toolkit"
NET_TOOLKIT_PORT = NET_TOOLKIT_DIR + "/port"
NODE_LINK_DIR = "components/akn_node_link"
NODE_LINK_PORT = NODE_LINK_DIR + "/port"
NODE_LINK_PORT_FILE = NODE_LINK_PORT + "/node_link_port.c"
ATTACK_STA_PORT = ATTACK_DIRS[0] + "/port/wifi_attack_port.c"
ATTACK_AP_PORT = ATTACK_DIRS[0] + "/port/wifi_ap_port.c"
WPS_AIR_PORT_FILE = ATTACK_DIRS[0] + "/port/wps_air_port.c"
WEBUI_DIR = "components/akn_webui"
WEBUI_PORT_FILE = WEBUI_DIR + "/port/webui_port.c"
CLI_DIR = "components/akn_cli"
CLI_PORT_FILE = CLI_DIR + "/port/cli_port.c"
NET_ATTACK_PORT = "components/akn_net_attack/port"
NET_ATTACK_PORT_FILE = NET_ATTACK_PORT + "/net_attack_port.c"

# Receive-side call set: name -> transport directory it may live in.
RX_CALLS = {
    "esp_wifi_init": WIFI_RX,
    "esp_wifi_deinit": WIFI_RX,
    "esp_wifi_set_storage": WIFI_RX,  # RAM only: nothing is written to NVS
    "esp_wifi_set_mode": WIFI_RX,  # WIFI_MODE_NULL only (checked below)
    "esp_wifi_start": WIFI_RX,
    "esp_wifi_stop": WIFI_RX,
    "esp_wifi_set_channel": WIFI_RX,  # the receiver's channel hop
    "esp_wifi_set_promiscuous": WIFI_RX,
    "esp_wifi_set_promiscuous_rx_cb": WIFI_RX,
    "esp_wifi_set_promiscuous_filter": WIFI_RX,
    "ble_gap_disc": BLE_RX,  # passive discovery (checked below)
    "ble_gap_disc_cancel": BLE_RX,
}

# Transmit-capable call set: name -> attack component that may call it.
TX_CALLS = {
    # Wi-Fi attack port (AKN-0001, AKN-0006, AKN-0007, AKN-0008, AKN-0009)
    "esp_wifi_80211_tx": ATTACK_DIRS[0],
    "esp_wifi_init": ATTACK_DIRS[0],
    "esp_wifi_deinit": ATTACK_DIRS[0],
    "esp_wifi_set_storage": ATTACK_DIRS[0],
    "esp_wifi_set_mode": ATTACK_DIRS[0],
    "esp_wifi_start": ATTACK_DIRS[0],
    "esp_wifi_stop": ATTACK_DIRS[0],
    "esp_wifi_set_channel": ATTACK_DIRS[0],
    "esp_wifi_set_promiscuous": ATTACK_DIRS[0],
    "esp_wifi_set_promiscuous_rx_cb": ATTACK_DIRS[0],
    "esp_wifi_set_promiscuous_filter": ATTACK_DIRS[0],
    # SoftAP control for the evil-twin port (AKN-0008, ADR-0059): AP config
    # selection and the station list read back for the running screen.
    "esp_wifi_set_config": ATTACK_DIRS[0],
    "esp_wifi_ap_get_sta_list": ATTACK_DIRS[0],
    # esp_netif calls the evil-twin softAP port already makes (unchanged,
    # ADR-0059); the station netif calls live in STA_CALLS below.
    "esp_netif_destroy": ATTACK_DIRS[0],
    "esp_netif_init": ATTACK_DIRS[0],
    "esp_netif_create_default_wifi_ap": ATTACK_DIRS[0],
    # BLE attack port (AKN-0010, ADR-0053)
    "ble_gap_adv_start": ATTACK_DIRS[1],
    "ble_gap_adv_stop": ATTACK_DIRS[1],
    "ble_gap_adv_active": ATTACK_DIRS[1],
    "ble_gap_adv_set_data": ATTACK_DIRS[1],
    "ble_gap_adv_rsp_set_data": ATTACK_DIRS[1],
    "ble_gap_adv_set_fields": ATTACK_DIRS[1],
    "ble_gap_adv_rsp_set_fields": ATTACK_DIRS[1],
    "ble_hs_synced": ATTACK_DIRS[1],
    "ble_hs_id_infer_auto": ATTACK_DIRS[1],
    "ble_hs_id_copy_addr": ATTACK_DIRS[1],
    "esp_bt_controller_get_status": ATTACK_DIRS[1],
}

# WPS on-air port (AKN-0028, ADR-0081): the raw-802.11 TX + promiscuous RX
# Wi-Fi calls it shares with the existing attack ports; allowed only in
# components/akn_wifi_attack/port/wps_air_port.c and pinned to WIFI_MODE_STA
# (unassociated station). The pure WPS air core (including wps_crypto/wps_dh/
# wps_air_core/wps_air_sm) carries no ESP-IDF header and no esp_* call at all.
WPS_AIR_CALLS = {
    "esp_wifi_init": WPS_AIR_PORT_FILE,
    "esp_wifi_deinit": WPS_AIR_PORT_FILE,
    "esp_wifi_set_storage": WPS_AIR_PORT_FILE,
    "esp_wifi_set_mode": WPS_AIR_PORT_FILE,
    "esp_wifi_start": WPS_AIR_PORT_FILE,
    "esp_wifi_stop": WPS_AIR_PORT_FILE,
    "esp_wifi_set_channel": WPS_AIR_PORT_FILE,
    "esp_wifi_set_promiscuous": WPS_AIR_PORT_FILE,
    "esp_wifi_set_promiscuous_rx_cb": WPS_AIR_PORT_FILE,
    "esp_wifi_set_promiscuous_filter": WPS_AIR_PORT_FILE,
    "esp_wifi_80211_tx": WPS_AIR_PORT_FILE,
}

# Web UI softAP port (AKN-0037, ADR-0085): the shared Wi-Fi AP calls and the
# AP netif calls, allowed only in components/akn_webui/port/webui_port.c and
# pinned to WIFI_MODE_AP below. lwIP sockets are checked separately below.
WEBUI_CALLS = {
    "esp_wifi_init": WEBUI_PORT_FILE,
    "esp_wifi_deinit": WEBUI_PORT_FILE,
    "esp_wifi_set_storage": WEBUI_PORT_FILE,
    "esp_wifi_set_mode": WEBUI_PORT_FILE,
    "esp_wifi_start": WEBUI_PORT_FILE,
    "esp_wifi_stop": WEBUI_PORT_FILE,
    "esp_wifi_set_config": WEBUI_PORT_FILE,
    "esp_wifi_ap_get_sta_list": WEBUI_PORT_FILE,
    "esp_netif_init": WEBUI_PORT_FILE,
    "esp_netif_create_default_wifi_ap": WEBUI_PORT_FILE,
    "esp_netif_destroy": WEBUI_PORT_FILE,
}

# Raw-L2 ARP attack port (AKN-0022, ADR-0071): the same raw-802.11 TX and
# promiscuous RX interface call set, allowed only in components/akn_net_attack/port
# and pinned to WIFI_MODE_STA (unassociated station) below.
NET_ATTACK_CALLS = {
    "esp_wifi_init": NET_ATTACK_PORT,
    "esp_wifi_deinit": NET_ATTACK_PORT,
    "esp_wifi_set_storage": NET_ATTACK_PORT,
    "esp_wifi_set_mode": NET_ATTACK_PORT,
    "esp_wifi_start": NET_ATTACK_PORT,
    "esp_wifi_stop": NET_ATTACK_PORT,
    "esp_wifi_set_channel": NET_ATTACK_PORT,
    "esp_wifi_set_promiscuous": NET_ATTACK_PORT,
    "esp_wifi_set_promiscuous_rx_cb": NET_ATTACK_PORT,
    "esp_wifi_set_promiscuous_filter": NET_ATTACK_PORT,
    "esp_wifi_80211_tx": NET_ATTACK_PORT,
}

# Calls shared by the GATT port and another allowed directory (AKN-0012).
GATT_CALLS = (
    "ble_gap_connect",
    "ble_gap_terminate",
    "ble_gap_conn_cancel",
    "ble_gap_disc",
    "ble_gap_disc_cancel",
    "ble_hs_synced",
    "ble_hs_id_infer_auto",
    "ble_hs_mbuf_to_flat",
    "esp_bt_controller_get_status",
)

# Station-mode network toolkit port (AKN-0016, ADR-0065): STA connect/config and the
# esp_netif/esp_ping calls used by the bounded discovery tools. Only that port directory
# may call them; the receive transports stay WIFI_MODE_NULL and the attack ports unchanged.
STA_CALLS = {
    "esp_wifi_init": NET_TOOLKIT_PORT,
    "esp_wifi_deinit": NET_TOOLKIT_PORT,
    "esp_wifi_set_storage": NET_TOOLKIT_PORT,
    "esp_wifi_set_mode": NET_TOOLKIT_PORT,  # WIFI_MODE_STA only (checked below)
    "esp_wifi_start": NET_TOOLKIT_PORT,
    "esp_wifi_stop": NET_TOOLKIT_PORT,
    "esp_wifi_connect": NET_TOOLKIT_PORT,
    "esp_wifi_disconnect": NET_TOOLKIT_PORT,
    "esp_wifi_set_config": NET_TOOLKIT_PORT,
    "esp_wifi_scan_start": NET_TOOLKIT_PORT,
    "esp_netif_init": NET_TOOLKIT_PORT,
    "esp_netif_create_default_wifi_sta": NET_TOOLKIT_PORT,
    "esp_netif_destroy_default_wifi": NET_TOOLKIT_PORT,
    "esp_netif_get_ip_info": NET_TOOLKIT_PORT,
    "esp_netif_get_dns_info": NET_TOOLKIT_PORT,
    "esp_ping_new_session": NET_TOOLKIT_PORT,
    "esp_ping_delete_session": NET_TOOLKIT_PORT,
    "esp_ping_start": NET_TOOLKIT_PORT,
    "esp_ping_stop": NET_TOOLKIT_PORT,
    "esp_ping_get_profile": NET_TOOLKIT_PORT,
}

# Node Link ESP-NOW port (AKN-0030, ADR-0077): the only esp_now_* caller in the
# main firmware plus the unassociated-STA Wi-Fi calls it shares with its own
# control channel; WIFI_MODE_STA only (checked below). Nothing else may call
# esp_now_*.
NODE_LINK_CALLS = {
    "esp_now_init": NODE_LINK_PORT,
    "esp_now_deinit": NODE_LINK_PORT,
    "esp_now_register_recv_cb": NODE_LINK_PORT,
    "esp_now_unregister_recv_cb": NODE_LINK_PORT,
    "esp_now_register_send_cb": NODE_LINK_PORT,
    "esp_now_unregister_send_cb": NODE_LINK_PORT,
    "esp_now_add_peer": NODE_LINK_PORT,
    "esp_now_del_peer": NODE_LINK_PORT,
    "esp_now_send": NODE_LINK_PORT,
    "esp_wifi_init": NODE_LINK_PORT,
    "esp_wifi_deinit": NODE_LINK_PORT,
    "esp_wifi_set_storage": NODE_LINK_PORT,
    "esp_wifi_set_mode": NODE_LINK_PORT,  # WIFI_MODE_STA only (checked below)
    "esp_wifi_start": NODE_LINK_PORT,
    "esp_wifi_stop": NODE_LINK_PORT,
    "esp_wifi_set_channel": NODE_LINK_PORT,
    "esp_wifi_set_ps": NODE_LINK_PORT,  # WIFI_PS_NONE: receive stays awake between frames (AKN-0040)
}

# Client-side GATT calls and discovery-group calls are allowed only in the GATT port;
# the port's exact list above covers the connect/terminate/identity calls, and any
# ble_gattc_* / ble_gap_disc* name is permitted in that directory alone (AKN-0012).
GATT_PREFIXES = ("ble_gattc_", "ble_gap_disc")


def is_gatt_call(name):
    return name.startswith(GATT_PREFIXES)

RADIO_CALL = re.compile(
    r"\b((?:esp_wifi|esp_now|esp_netif|esp_ping|ble_gap|ble_gattc|ble_gatts|ble_hs|esp_ble|esp_bt)_[A-Za-z0-9_]+)\s*\("
)

# Any esp_* call in a pure attack core (covers esp_timer/esp_random/esp_mac
# too: the WPS air engine is pure and must stay free of ESP-IDF calls).
ESP_ANY_CALL = re.compile(r"\b(esp_[A-Za-z0-9_]+)\s*\(")

# Primitives that must never appear in a receive transport.
RX_FORBIDDEN = re.compile(
    r"\b("
    r"esp_wifi_80211_tx|esp_now_[A-Za-z0-9_]+|"
    r"ble_gap_adv_[A-Za-z0-9_]+|ble_gap_ext_adv_[A-Za-z0-9_]+|ble_gap_connect|"
    r"ble_gap_ext_connect|ble_gattc_[A-Za-z0-9_]+|ble_gatts_[A-Za-z0-9_]+|"
    r"WIFI_MODE_AP|WIFI_MODE_STA|WIFI_MODE_APSTA|WIFI_MODE_NAN"
    r")\b",
    re.IGNORECASE,
)

ESP_HEADER = re.compile(
    r"^\s*#\s*include\s*[<\"](?:esp_|freertos/|driver/|soc/|hal/|nvs|rom/|lwip/|mbedtls/|psa/)"
)

# TLS client calls (AKN-0017, ADR-0066): only the Network Toolkit port may call them.
TLS_CALL = re.compile(
    r"\b((?:mbedtls_(?:ssl|pk|x509|ctr_drbg|entropy)_[A-Za-z0-9_]+|psa_crypto_init))\s*\("
)

# lwIP BSD socket calls: only the three network ports may use them (AKN-0037).
# Member calls (ops->accept(), cb->send()) are the pure cores' abstractions, not
# the socket API; the global check looks for the server-socket primitives.
SOCKET_CALL = re.compile(
    r"(?<!->)(?<!\.)\b(socket|bind|listen|accept|recv|recvfrom|send|sendto|setsockopt|getsockopt)\s*\("
)
SOCKET_PRIMITIVE = re.compile(
    r"(?<!->)(?<!\.)\b(socket|bind|listen|setsockopt|getsockopt|recvfrom|sendto)\s*\("
)

KEY_MATERIAL = re.compile(
    r"\b[A-Za-z0-9_]*(?:eapol|pmkid|wpa_psk|passphrase|password)[A-Za-z0-9_]*\b", re.IGNORECASE
)

SEND_NAME = re.compile(r"\b(akn_(?:wifi|ble)_transport_[A-Za-z0-9_]*(?:tx|send|inject|transmit|"
                       r"adv|beacon|write)[A-Za-z0-9_]*)\s*\(")

# USB-Serial/JTAG driver calls: the Serial CLI port is the only caller (AKN-0039).
USB_SERIAL_CALL = re.compile(r"\b(usb_serial_jtag_[A-Za-z0-9_]+)\s*\(")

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


def in_dir(rel, d):
    return rel == d or rel.startswith(d + "/")


def is_attack_core(rel):
    return any(in_dir(rel, d) and "/port/" not in rel for d in ATTACK_DIRS)


def is_net_toolkit_core(rel):
    return in_dir(rel, NET_TOOLKIT_DIR) and "/port/" not in rel


def is_node_link_core(rel):
    return in_dir(rel, NODE_LINK_DIR) and "/port/" not in rel


def is_webui_core(rel):
    return in_dir(rel, WEBUI_DIR) and "/port/" not in rel


def is_cli_core(rel):
    return in_dir(rel, CLI_DIR) and "/port/" not in rel


def check(root):
    """Return a list of findings (strings); empty means the tree follows the radio policy."""
    findings = []
    for path in sources(root):
        rel = path.relative_to(root).as_posix()
        raw = path.read_text(encoding="utf-8", errors="replace")
        code = strip(raw)

        rx_dir = any(in_dir(rel, d) for d in (WIFI_RX, BLE_RX))
        if rx_dir:
            for m in RX_FORBIDDEN.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: forbidden transmit primitive "
                                f"'{m.group(1)}' in a receive-only transport")

        if is_attack_core(rel):
            for m in ESP_HEADER.finditer(raw):
                findings.append(f"{rel}:{line_of(raw, m.start())}: pure attack core includes an "
                                f"ESP-IDF header")
            for m in RADIO_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: pure attack core calls radio "
                                f"API '{m.group(1)}' (radio calls belong in port/)")
            radio_spans = {m.start() for m in RADIO_CALL.finditer(code)}
            for m in ESP_ANY_CALL.finditer(code):
                if m.start() in radio_spans:
                    continue
                findings.append(f"{rel}:{line_of(code, m.start())}: pure attack core calls ESP "
                                f"API '{m.group(1)}' (pure cores stay ESP-IDF-free)")
            if "dot11" in path.name or "beacon" in path.name:
                for m in KEY_MATERIAL.finditer(code):
                    findings.append(f"{rel}:{line_of(code, m.start())}: frame builder names key "
                                    f"material '{m.group(0)}'")

        if is_net_toolkit_core(rel):
            for m in ESP_HEADER.finditer(raw):
                findings.append(f"{rel}:{line_of(raw, m.start())}: pure net toolkit core includes "
                                f"an ESP-IDF/lwIP/mbedTLS header")
            for m in RADIO_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: pure net toolkit core calls "
                                f"radio API '{m.group(1)}' (calls belong in port/)")
        if is_node_link_core(rel):
            for m in ESP_HEADER.finditer(raw):
                findings.append(f"{rel}:{line_of(raw, m.start())}: pure node link core includes "
                                f"an ESP-IDF header")
            for m in RADIO_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: pure node link core calls "
                                f"radio API '{m.group(1)}' (calls belong in port/)")
        if is_webui_core(rel):
            for m in ESP_HEADER.finditer(raw):
                findings.append(f"{rel}:{line_of(raw, m.start())}: pure webui core includes an "
                                f"ESP-IDF/lwIP/NVS header")
            for m in RADIO_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: pure webui core calls radio "
                                f"API '{m.group(1)}' (calls belong in port/)")
            for m in SOCKET_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: pure webui core calls socket "
                                f"API '{m.group(1)}' (calls belong in port/)")
        if is_cli_core(rel):
            for m in ESP_HEADER.finditer(raw):
                findings.append(f"{rel}:{line_of(raw, m.start())}: pure cli core includes an "
                                f"ESP-IDF header")
            for m in RADIO_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: pure cli core calls radio "
                                f"API '{m.group(1)}' (calls belong in port/)")
        for m in USB_SERIAL_CALL.finditer(code):
            if rel != CLI_PORT_FILE:
                findings.append(f"{rel}:{line_of(code, m.start())}: usb-serial/jtag call "
                                f"'{m.group(1)}' outside {CLI_PORT_FILE}")
        if not in_dir(rel, NET_TOOLKIT_PORT):
            for m in TLS_CALL.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: TLS call '{m.group(1)}' "
                                f"outside {NET_TOOLKIT_PORT}")

        for m in RADIO_CALL.finditer(code):
            name = m.group(1)
            where = f"{rel}:{line_of(code, m.start())}"
            if rx_dir and RX_FORBIDDEN.fullmatch(name):
                continue  # already reported above
            ok_rx = name in RX_CALLS and in_dir(rel, RX_CALLS[name])
            ok_tx = name in TX_CALLS and in_dir(rel, TX_CALLS[name])
            ok_sta = name in STA_CALLS and in_dir(rel, STA_CALLS[name])
            ok_net_attack = name in NET_ATTACK_CALLS and in_dir(rel, NET_ATTACK_CALLS[name])
            ok_node = name in NODE_LINK_CALLS and in_dir(rel, NODE_LINK_CALLS[name])
            ok_wps = name in WPS_AIR_CALLS and rel == WPS_AIR_CALLS[name]
            ok_webui = name in WEBUI_CALLS and rel == WEBUI_CALLS[name]
            ok_gatt = (in_dir(rel, GATT_PORT) and
                       (name in GATT_CALLS or is_gatt_call(name)))
            if ok_rx or ok_tx or ok_sta or ok_net_attack or ok_node or ok_wps or ok_webui or ok_gatt:
                continue
            if name in RX_CALLS:
                findings.append(f"{where}: radio call '{name}' outside {RX_CALLS[name]}")
            elif name in TX_CALLS:
                findings.append(f"{where}: transmit call '{name}' outside {TX_CALLS[name]}")
            elif name in STA_CALLS:
                findings.append(f"{where}: station call '{name}' outside {STA_CALLS[name]}")
            elif name in NET_ATTACK_CALLS:
                findings.append(f"{where}: raw-L2 attack call '{name}' outside "
                                f"{NET_ATTACK_CALLS[name]}")
            elif name in NODE_LINK_CALLS:
                findings.append(f"{where}: node link call '{name}' outside "
                                f"{NODE_LINK_CALLS[name]}")
            elif name in WEBUI_CALLS:
                findings.append(f"{where}: webui call '{name}' outside {WEBUI_CALLS[name]}")
            elif name in GATT_CALLS or is_gatt_call(name):
                findings.append(f"{where}: GATT client call '{name}' outside {GATT_PORT}")
            else:
                findings.append(f"{where}: radio call '{name}' is not on the radio policy list")

        socket_allowed = (rel == WEBUI_PORT_FILE or rel == ATTACK_AP_PORT or
                          in_dir(rel, NET_TOOLKIT_PORT))
        if not socket_allowed:
            for m in SOCKET_PRIMITIVE.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: socket call '{m.group(1)}' "
                                f"outside the allowed network ports ({WEBUI_PORT_FILE}, "
                                f"{ATTACK_AP_PORT}, {NET_TOOLKIT_PORT})")

        if rel.startswith((WIFI_RX + "/include/", BLE_RX + "/include/")):
            for m in SEND_NAME.finditer(code):
                findings.append(f"{rel}:{line_of(code, m.start())}: transport API "
                                f"'{m.group(1)}' names a send path")

    wifi = root / WIFI_RX / "wifi_transport.c"
    ble = root / BLE_RX / "ble_transport.c"
    if wifi.is_file():
        code = strip(wifi.read_text(encoding="utf-8"))
        modes = re.findall(r"esp_wifi_set_mode\s*\(\s*([A-Za-z0-9_]+)\s*\)", code)
        if not modes or any(m != "WIFI_MODE_NULL" for m in modes):
            findings.append(f"{WIFI_RX}/wifi_transport.c: esp_wifi_set_mode must be "
                            f"WIFI_MODE_NULL only (found {modes or 'none'})")
    else:
        findings.append(f"{WIFI_RX}/wifi_transport.c: missing")
    if ble.is_file():
        code = strip(ble.read_text(encoding="utf-8"))
        if not re.search(r"\.passive\s*=\s*1\s*;", code):
            findings.append(f"{BLE_RX}/ble_transport.c: the discovery is not passive "
                            f"(params.passive = 1)")
        if re.search(r"\.passive\s*=\s*0\s*;", code):
            findings.append(f"{BLE_RX}/ble_transport.c: an active discovery (passive = 0)")
    else:
        findings.append(f"{BLE_RX}/ble_transport.c: missing")
    node_link_port = root / NODE_LINK_PORT_FILE
    if node_link_port.is_file():
        code = strip(node_link_port.read_text(encoding="utf-8"))
        modes = re.findall(r"esp_wifi_set_mode\s*\(\s*([A-Za-z0-9_]+)\s*\)", code)
        if not modes or any(m != "WIFI_MODE_STA" for m in modes):
            findings.append(f"{NODE_LINK_PORT_FILE}: esp_wifi_set_mode must be WIFI_MODE_STA only "
                            f"(found {modes or 'none'})")
    else:
        findings.append(f"{NODE_LINK_PORT_FILE}: missing")
    cli_port = root / CLI_PORT_FILE
    if not cli_port.is_file():
        findings.append(f"{CLI_PORT_FILE}: missing")
    net_port = root / NET_TOOLKIT_PORT / "net_toolkit_port.c"
    if net_port.is_file():
        code = strip(net_port.read_text(encoding="utf-8"))
        modes = re.findall(r"esp_wifi_set_mode\s*\(\s*([A-Za-z0-9_]+)\s*\)", code)
        if not modes or any(m != "WIFI_MODE_STA" for m in modes):
            findings.append(f"{NET_TOOLKIT_PORT}/net_toolkit_port.c: esp_wifi_set_mode must be "
                            f"WIFI_MODE_STA only (found {modes or 'none'})")
    for rel, want in ((ATTACK_STA_PORT, "WIFI_MODE_STA"),
                      (ATTACK_AP_PORT, "WIFI_MODE_AP"),
                      (NET_ATTACK_PORT_FILE, "WIFI_MODE_STA"),
                      (WPS_AIR_PORT_FILE, "WIFI_MODE_STA"),
                      (WEBUI_PORT_FILE, "WIFI_MODE_AP")):
        port = root / rel
        if not port.is_file():
            findings.append(f"{rel}: missing")
            continue
        code = strip(port.read_text(encoding="utf-8"))
        modes = re.findall(r"esp_wifi_set_mode\s*\(\s*([A-Za-z0-9_]+)\s*\)", code)
        if not modes or any(m != want for m in modes):
            findings.append(f"{rel}: esp_wifi_set_mode must be {want} only "
                            f"(found {modes or 'none'})")
    return findings


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[1])
    ap.add_argument("--root", default=str(Path(__file__).resolve().parent.parent))
    args = ap.parse_args(argv)
    findings = check(Path(args.root))
    if findings:
        print("Radio policy violated (AKN-0001 AC 4, SECURITY_SCOPE §3):", file=sys.stderr)
        for f in findings:
            print("  " + f, file=sys.stderr)
        return 1
    print(f"OK: radio policy ({len(RX_CALLS)} receive calls in their transports, "
          f"{len(TX_CALLS)} transmit calls in the attack ports only, "
          f"{len(STA_CALLS)} station calls in the net toolkit port only, "
          f"{len(NET_ATTACK_CALLS)} raw-L2 attack calls in the net attack port only, "
          f"{len(NODE_LINK_CALLS)} node link ESP-NOW/STA calls in the node link port only, "
          f"{len(WEBUI_CALLS)} webui softAP/netif calls in the webui port only, "
          f"{len(GATT_CALLS)}+ GATT client calls in the GATT port only; "
          f"modes: rx=WIFI_MODE_NULL, attack_tx=WIFI_MODE_STA, "
          f"attack_ap=WIFI_MODE_AP, webui_ap=WIFI_MODE_AP, net=WIFI_MODE_STA, "
          f"net_attack=WIFI_MODE_STA, node_link=WIFI_MODE_STA).")
    return 0


if __name__ == "__main__":
    sys.exit(main())
