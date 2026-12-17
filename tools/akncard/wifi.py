"""akncard — the Wi-Fi/BLE survey file (docs/wifi-format.md, written by wifi_log.c and
ble_svc_line()). Format v2 adds per-AP details and the security audit; v1 files (the seed
on the test image) still parse. No reader exists in the firmware's UI path beyond its own
line parser; this is the reference. Grammar from the format document.
"""
import re

from ._util import Cursor, uint
from .errors import ParseError

HEADER = "# akn-one wifi survey v2"
HEADER_V1 = "# akn-one wifi survey v1"
MAX_LINE = 255
_BSSID = r"[0-9a-f]{2}(?::[0-9a-f]{2}){5}"
_NAME = r"[!-~]+|-"
_SSID_HEX = r"[0-9a-f]+|-"
_PHY = r"11b|11g|11n|unknown"
_GROUPS = {"NONE", "GROUP", "WEP40", "WEP104", "TKIP", "CCMP", "GCMP", "GCMP256", "CCMP256",
           "UNKNOWN"}


def _m(lineno, pattern, line, what):
    m = re.match(pattern, line)
    if m is None:
        raise ParseError(lineno, "%s (%r)" % (what, line))
    return m


def _ssid_bytes(lineno, s):
    if s == "-":
        return ""
    if len(s) % 2 != 0 or len(s) > 64:
        raise ParseError(lineno, "ssid hex must be 1..32 bytes (%r)" % s)
    return bytes.fromhex(s).decode("latin-1")


def parse(text):
    c = Cursor(text, MAX_LINE)
    ln, header = c.take()
    if header not in (HEADER, HEADER_V1):
        raise ParseError(ln, "expected %r (%r)" % (HEADER, header))
    v2 = header == HEADER
    out = {"format": "wifi"}
    ln, line = c.take()
    m = _m(ln, r"\Awifi channel=(\d+) aps=(\d+) frames=(\d+) captures=(\d+)/(\d+)\Z", line, "wifi")
    out["channel"] = uint(ln, "channel", m.group(1), 0, 14)
    aps = uint(ln, "aps", m.group(2), 0, 32)
    out["frames"] = uint(ln, "frames", m.group(3), 0, 4294967295)
    held = uint(ln, "held", m.group(4), 0, 64)
    out["captures_pushed"] = uint(ln, "pushed", m.group(5), 0, 4294967295)

    out["channels"] = []
    while not c.at_end() and c.peek()[1].startswith("chan="):
        ln, line = c.take()
        m = _m(ln, r"\Achan=(\d+) frames=(\d+) rssi=(-?\d+)/(-?\d+)/(-?\d+)\Z", line, "chan")
        out["channels"].append({
            "channel": uint(ln, "channel", m.group(1), 1, 14),
            "frames": uint(ln, "frames", m.group(2), 1, 4294967295),
            "rssi_min": _dbm(ln, m.group(3)), "rssi_max": _dbm(ln, m.group(4)),
            "rssi_last": _dbm(ln, m.group(5))})
    if len(out["channels"]) > 14:
        raise ParseError(ln, "more than 14 channel lines")

    out["aps"] = []
    out["ap_details"] = []
    out["security"] = []
    for _ in range(aps):
        ln, line = c.take()
        if not v2:
            m = _m(ln, r"\Aap=(%s)\Z" % _BSSID, line, "ap")
            out["aps"].append(m.group(1))
            continue
        m = _m(ln, r"\Aap=(%s) ssid=(%s) channel=(\d+) band=2\.4 phy=(%s) "
                   r"rssi=(-?\d+)/(-?\d+)/(-?\d+) frames=(\d+) first=(\d+) last=(\d+)\Z"
               % (_BSSID, _SSID_HEX, _PHY), line, "ap")
        bssid = m.group(1)
        out["aps"].append(bssid)
        out["ap_details"].append({
            "bssid": bssid,
            "ssid_hex": m.group(2),
            "ssid": _ssid_bytes(ln, m.group(2)),
            "channel": uint(ln, "channel", m.group(3), 1, 14),
            "band": "2.4",
            "phy": m.group(4),
            "rssi": _dbm(ln, m.group(5)), "rssi_min": _dbm(ln, m.group(6)),
            "rssi_max": _dbm(ln, m.group(7)),
            "frames": uint(ln, "frames", m.group(8), 1, 4294967295),
            "first_us": uint(ln, "first", m.group(9), 0, 2**64 - 1),
            "last_us": uint(ln, "last", m.group(10), 0, 2**64 - 1),
        })
    if v2:
        for _ in range(aps):
            ln, line = c.take()
            m = _m(ln, r"\Asec=(%s) label=(%s) group=([A-Z0-9]+) ciphers=0x([0-9a-f]{1,8}) "
                       r"akms=0x([0-9a-f]{1,8}) pmf=([01]{2}) wps=(absent|enabled|locked) "
                       r"open=([01]) wep=([01]) rsn=([01]) wpa=([01]) privacy=([01]) "
                       r"wps_cfg=([01]) wps_locked=([01]) wps_ver=(\d+) wps_present=([01]) "
                       r"malformed=0x([0-9a-f]{1,2})\Z" % (_BSSID, _NAME), line, "sec")
            if m.group(3) not in _GROUPS:
                raise ParseError(ln, "sec group unknown (%r)" % m.group(3))
            if m.group(1) not in out["aps"]:
                raise ParseError(ln, "sec bssid without an ap line (%r)" % m.group(1))
            if m.group(7) == "enabled" and m.group(16) == "0":
                raise ParseError(ln, "sec wps enabled without presence")
            out["security"].append({
                "bssid": m.group(1), "label": m.group(2), "group": m.group(3),
                "ciphers": int(m.group(4), 16), "akms": int(m.group(5), 16),
                "pmf_capable": m.group(6)[0] == "1",
                "pmf_required": m.group(6)[1] == "1",
                "wps": m.group(7), "open": m.group(8) == "1", "wep": m.group(9) == "1",
                "rsn": m.group(10) == "1", "wpa": m.group(11) == "1",
                "privacy": m.group(12) == "1", "wps_configured": m.group(13) == "1",
                "wps_locked": m.group(14) == "1",
                "wps_version": uint(ln, "wps_ver", m.group(15), 0, 255),
                "wps_present": m.group(16) == "1",
                "malformed": int(m.group(17), 16),
            })

    out["captures"] = []
    for _ in range(held):
        ln, line = c.take()
        m = _m(ln, r"\Ach=(\d+) t=(\d+)/(\d+) rssi=(-?\d+) bssid=(%s) seq=(\d+)\Z" % _BSSID,
               line, "capture")
        out["captures"].append({
            "channel": uint(ln, "channel", m.group(1), 1, 14),
            "type": uint(ln, "type", m.group(2), 0, 3),
            "subtype": uint(ln, "subtype", m.group(3), 0, 15),
            "rssi": _dbm(ln, m.group(4)), "bssid": m.group(5),
            "seq": uint(ln, "seq", m.group(6), 0, 4095)})

    ln, line = c.take()
    m = _m(ln, r"\Able devices=(\d+) reports=(\d+)\Z", line, "ble")
    devices = uint(ln, "devices", m.group(1), 0, 32)
    out["ble_reports"] = uint(ln, "reports", m.group(2), 0, 4294967295)
    out["devices"] = []
    for _ in range(devices):
        ln, line = c.take()
        m = _m(ln, r"\Adev=(%s) type=(\d+) rssi=(-?\d+) name=(%s)\Z" % (_BSSID, _NAME), line, "dev")
        out["devices"].append({
            "addr": m.group(1), "type": uint(ln, "type", m.group(2), 0, 255),
            "rssi": _dbm(ln, m.group(3)), "name": m.group(4)})

    c.expect("-- end --")
    c.done()
    return out


def _dbm(lineno, s):
    """A signed dBm: a plain integer, no leading zeros, -127..0."""
    m = re.match(r"\A(-?)(\d+)\Z", s)
    if m is None or (len(m.group(2)) > 1 and m.group(2)[0] == "0"):
        raise ParseError(lineno, "rssi: a dBm integer (%r)" % s)
    v = -int(m.group(2)) if m.group(1) else int(m.group(2))
    if v < -127 or v > 0:
        raise ParseError(lineno, "rssi out of range -127..0 (%d)" % v)
    return v
