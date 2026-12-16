"""starkcard — the Wi-Fi/BLE survey file (docs/wifi-format.md, written by wifi_log.c and
ble_svc_line()). Aggregate and header fields only; no reader exists in the firmware, so this is
the reference. Grammar from the format document.
"""
import re

from ._util import Cursor, uint
from .errors import ParseError

HEADER = "# stark-one wifi survey v1"
MAX_LINE = 79
_BSSID = r"[0-9a-f]{2}(?::[0-9a-f]{2}){5}"
_NAME = r"[!-~]+|-"


def _m(lineno, pattern, line, what):
    m = re.match(pattern, line)
    if m is None:
        raise ParseError(lineno, "%s (%r)" % (what, line))
    return m


def parse(text):
    c = Cursor(text, MAX_LINE)
    c.expect(HEADER)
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
    for _ in range(aps):
        ln, line = c.take()
        m = _m(ln, r"\Aap=(%s)\Z" % _BSSID, line, "ap")
        out["aps"].append(m.group(1))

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
