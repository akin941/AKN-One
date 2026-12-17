#!/usr/bin/env python3
"""Generates docs/archive/legacy-bringup/kit/assembly.html, the stage-by-stage breadboard assembly guide
(AKN-1606, ADR-0045).

Every figure and every numbered step comes from the one element list below, so a picture and
its step text cannot disagree. The GPIO numbers are checked against
components/akn_board/board_devkitc1_kit.c before anything is written; a mismatch fails.

Usage:  scripts/gen_kit_assembly.py            (writes the HTML)
        scripts/gen_kit_assembly.py --out FILE (writes it elsewhere; scripts/check.sh compares)
        scripts/render_kit_pdf.sh              (renders wiring.pdf and assembly.pdf)
"""
import html
import re
import sys
from pathlib import Path

REPO = Path(__file__).resolve().parent.parent
OUT = REPO / "docs" / "archive" / "legacy-bringup" / "kit" / "assembly.html"
BOARD_SRC = REPO / "components" / "akn_board" / "board_devkitc1_kit.c"

# ---------------------------------------------------------------------------------------------
# Pin contract (checked against the board source)
# ---------------------------------------------------------------------------------------------
GPIO = {
    "sclk": 12, "mosi": 11, "miso": 13, "tft_dc": 9, "tft_rst": 14, "tft_bl": 21,
    "tft_sclk": 10, "tft_mosi": 3, "nfc_spi_cs": 40, "nfc_spi_rst": 41, "buzzer": 17,
    "led_status": 18, "sd_cs": 8, "ir_tx": 47, "ir_rx": 48,
}
KEYS = [("UP", 4), ("DOWN", 5), ("LEFT", 6), ("RIGHT", 7), ("OK", 15), ("BACK", 16)]

# ESP32-S3-DevKitC-1 headers, pin 1 at the antenna end (Espressif user guide v1.1).
J1 = ["3V3", "3V3", "RST", "4", "5", "6", "7", "15", "16", "17", "18", "8", "3", "46", "9",
      "10", "11", "12", "13", "14", "5V", "G"]
J3 = ["G", "TX", "RX", "1", "2", "42", "41", "40", "39", "38", "37", "36", "35", "0", "45",
      "48", "47", "21", "20", "19", "G", "G"]


def check_pins():
    src = BOARD_SRC.read_text(encoding="utf-8")
    for name, gpio in GPIO.items():
        m = re.search(r"\.%s\s*=\s*(-?\d+)" % re.escape(name), src)
        if not m or int(m.group(1)) != gpio:
            sys.exit("gen_kit_assembly: .%s is not %d in %s" % (name, gpio, BOARD_SRC))
    m = re.search(r"\.key\s*=\s*\{([^}]*)\}", src)
    keys = [int(v) for v in m.group(1).split(",")] if m else []
    if keys != [g for _, g in KEYS]:
        sys.exit("gen_kit_assembly: .key is %s, the guide expects %s" % (keys, KEYS))


def header_of(gpio):
    """Returns ('J1' | 'J3', pin number) for a GPIO."""
    for name, hdr in (("J1", J1), ("J3", J3)):
        if str(gpio) in hdr:
            return name, hdr.index(str(gpio)) + 1
    raise ValueError(gpio)


# ---------------------------------------------------------------------------------------------
# Geometry
# ---------------------------------------------------------------------------------------------
P = 10
ROWY = {"T+": 12, "T-": 22, "j": 40, "i": 50, "h": 60, "g": 70, "f": 80,
        "e": 100, "d": 110, "c": 120, "b": 130, "a": 140, "B-": 158, "B+": 168}
UPPER = "jihgf"
LOWER = "edcba"


class Board:
    def __init__(self, x, y, ncols, title, swap_top=False):
        self.x, self.y, self.n, self.title = x, y, ncols, title
        # NOTE: swap_top models boards whose j-side rail pair is + inside (next to row j) and
        # − outside; the default drawing has − inside. The kit's own 830 board is swapped.
        self.rowy = dict(ROWY)
        if swap_top:
            self.rowy["T+"], self.rowy["T-"] = ROWY["T-"], ROWY["T+"]
        self.w = 40 + (ncols - 1) * P
        self.h = 180
        self.title_above = True

    def cx(self, c):
        return self.x + 20 + (c - 1) * P

    def pt(self, c, r):
        return (self.cx(c), self.y + self.rowy[r])

    def svg(self):
        x, y, w, h = self.x, self.y, self.w, self.h
        o = ['<rect x="%d" y="%d" width="%d" height="%d" rx="5" fill="#f6f5ef" stroke="#9a978c"'
             ' stroke-width="1.2"/>' % (x, y, w, h)]
        o.append('<rect x="%d" y="%d" width="%d" height="8" fill="#e4e2d8"/>'
                 % (x + 6, y + 86, w - 12))
        # rail lines
        for r, col in (("T+", "#d32f2f"), ("T-", "#1e5aa8"), ("B-", "#1e5aa8"), ("B+", "#d32f2f")):
            pair = ("T+", "T-") if r.startswith("T") else ("B+", "B-")
            outer_first = self.rowy[r] == min(self.rowy[q] for q in pair)
            inner_top = r.startswith("T") and not outer_first
            ly = y + self.rowy[r] + (-6 if outer_first else (4 if inner_top else 6))
            o.append('<line x1="%d" y1="%d" x2="%d" y2="%d" stroke="%s" stroke-width="1.4"/>'
                     % (x + 12, ly, x + w - 12, ly, col))
            sign = "+" if r.endswith("+") else "−"
            for sx in (x + 7, x + w - 7):
                o.append('<text x="%d" y="%d" font-size="8" font-weight="bold" fill="%s" '
                         'text-anchor="middle" dominant-baseline="central">%s</text>'
                         % (sx, y + self.rowy[r], col, sign))
        holes = []
        for c in range(1, self.n + 1):
            hx = self.cx(c)
            for r in ROWY:
                hy = y + self.rowy[r]
                holes.append('<rect x="%.1f" y="%.1f" width="4" height="4" rx="0.6"/>'
                             % (hx - 2, hy - 2))
        o.append('<g fill="#6b6b6b">%s</g>' % "".join(holes))
        nums = []
        for c in range(1, self.n + 1):
            if c == 1 or c % 5 == 0:
                for ny in (y + 34, y + 150):
                    nums.append('<text x="%d" y="%d">%d</text>' % (self.cx(c), ny, c))
        o.append('<g font-size="6.5" fill="#555" text-anchor="middle">%s</g>' % "".join(nums))
        let = []
        for r in UPPER + LOWER:
            for lx in (x + 9, x + w - 9):
                let.append('<text x="%d" y="%d" dominant-baseline="central">%s</text>'
                           % (lx, y + ROWY[r], r))
        o.append('<g font-size="6.5" fill="#888" text-anchor="middle">%s</g>' % "".join(let))
        ty = y - 4 if self.title_above else y + h + 11
        o.append('<text x="%d" y="%d" font-size="9" font-weight="bold" fill="#444">%s</text>'
                 % (x + 4, ty, self.title))
        return "".join(o)


DISPLAY_PINS = ["GND", "VCC", "SCL", "SDA", "RES", "DC", "BLK"]
SB = Board(30, 36, 30, "KÜÇÜK BOARD (400) — yalnız ESP32")
BB = Board(30, 254, 63, "BÜYÜK BOARD (830) — güç rayları, butonlar, LED, buzzer, IR",
           swap_top=True)
BB.title_above = False
CANVAS = (0, 0, 745, 500)

MOD_PIN_Y = 210


def esp_hole(gpio_or_name, header=None, pin=None):
    """The free hole next to an ESP32 pin on the small board."""
    if header is None:
        header, pin = header_of(gpio_or_name)
    return SB.pt(pin, "a" if header == "J1" else "j")


# ---------------------------------------------------------------------------------------------
# Drawing primitives -> (svg, badge point)
# ---------------------------------------------------------------------------------------------
def _end(p, color, female=False):
    if female:
        return ('<rect x="%.1f" y="%.1f" width="6" height="6" fill="#333" stroke="%s" '
                'stroke-width="1.4"/>' % (p[0] - 3, p[1] - 3, color))
    return ('<circle cx="%.1f" cy="%.1f" r="2.6" fill="%s" stroke="#fff" stroke-width="0.8"/>'
            % (p[0], p[1], color))


def _path(d, color):
    return ('<path d="%s" fill="none" stroke="#fff" stroke-width="4.2" stroke-linecap="round" '
            'stroke-linejoin="round"/><path d="%s" fill="none" stroke="%s" stroke-width="2.4" '
            'stroke-linecap="round" stroke-linejoin="round"/>' % (d, d, color))


def bez(p1, p2, c1, c2, color, fem1=False, fem2=False):
    d = "M%.1f,%.1f C%.1f,%.1f %.1f,%.1f %.1f,%.1f" % (p1 + c1 + c2 + p2)
    mid = tuple((p1[k] + 3 * c1[k] + 3 * c2[k] + p2[k]) / 8 for k in (0, 1))
    return _path(d, color) + _end(p1, color, fem1) + _end(p2, color, fem2), mid


def quad(p1, p2, ctl, color):
    d = "M%.1f,%.1f Q%.1f,%.1f %.1f,%.1f" % (p1 + ctl + p2)
    mid = tuple((p1[k] + 2 * ctl[k] + p2[k]) / 4 for k in (0, 1))
    return _path(d, color) + _end(p1, color) + _end(p2, color), mid


def ortho(points, color, fem_end=False):
    d = "M%.1f,%.1f " % points[0] + " ".join("L%.1f,%.1f" % p for p in points[1:])
    a, b = points[-2], points[-1]
    mid = ((a[0] + b[0]) / 2, (a[1] + b[1]) / 2)
    return _path(d, color) + _end(points[0], color) + _end(points[-1], color, fem_end), mid


BAND = {"black": "#111", "brown": "#7b4a2a", "red": "#e53935", "orange": "#fb8c00",
        "gold": "#c9a227"}
RES_BANDS = {"33 Ω": ["orange", "orange", "black", "gold"],
             "100 Ω": ["brown", "black", "brown", "gold"],
             "330 Ω": ["orange", "orange", "brown", "gold"],
             "1 kΩ": ["brown", "black", "red", "gold"],
             "10 kΩ": ["brown", "black", "orange", "gold"]}


def resistor(p1, p2, value, label_dy=-8):
    import math
    mx, my = (p1[0] + p2[0]) / 2, (p1[1] + p2[1]) / 2
    ang = math.degrees(math.atan2(p2[1] - p1[1], p2[0] - p1[0]))
    bands = "".join('<rect x="%.1f" y="-3.2" width="1.8" height="6.4" fill="%s"/>'
                    % (bx, BAND[c]) for bx, c in zip((-6, -3, 0, 4.5), RES_BANDS[value]))
    s = ('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="#8a8a8a" stroke-width="1.3"/>'
         % (p1 + p2))
    s += ('<g transform="translate(%.1f,%.1f) rotate(%.1f)"><rect x="-8.5" y="-3.4" width="17" '
          'height="6.8" rx="2.5" fill="#e8d3a6" stroke="#8d7a55" stroke-width="0.7"/>%s</g>'
          % (mx, my, ang, bands))
    s += _end(p1, "#8a8a8a") + _end(p2, "#8a8a8a")
    s += ('<text x="%.1f" y="%.1f" font-size="6.5" text-anchor="middle" font-weight="bold" '
          'fill="#5d4a20">%s</text>' % (mx, my + label_dy, value))
    vertical = abs(p2[1] - p1[1]) > abs(p2[0] - p1[0])
    return s, ((mx - 11, my) if vertical else (mx + 13, my - 9))


def led(anode, cathode, fill, label, up=True):
    mx = (anode[0] + cathode[0]) / 2
    by = anode[1] + (-11 if up else 11)
    s = "".join('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="#999" stroke-width="1.3"/>'
                % (p[0], p[1], mx + (p[0] - mx) * 0.5, by) for p in (anode, cathode))
    s += ('<circle cx="%.1f" cy="%.1f" r="6" fill="%s" stroke="#555" stroke-width="0.8"/>'
          % (mx, by, fill))
    s += ('<line x1="%.1f" y1="%.1f" x2="%.1f" y2="%.1f" stroke="#555" stroke-width="1.2"/>'
          % (mx + 6, by - 4, mx + 6, by + 4))
    s += _end(anode, "#999") + _end(cathode, "#999")
    s += ('<text x="%.1f" y="%.1f" font-size="7" font-weight="bold" fill="#c62828" '
          'text-anchor="middle">+</text>' % (anode[0] - 4, anode[1] + (-3 if up else 9)))
    s += ('<text x="%.1f" y="%.1f" font-size="6.5" text-anchor="middle" font-weight="bold">%s'
          '</text>' % (mx, by + (-9 if up else 14), label))
    return s, (mx, by)


BUTTON_ROWS = {"straddle": ("f", "e"), "upper": ("i", "f"), "lower": ("e", "b")}


def button(col, label, place="straddle", board=None):
    """A 6x6 mm button: across the channel, or inside one half (legs three rows apart)."""
    b = board or BB
    rt, rb = BUTTON_ROWS[place]
    x1, x2 = b.cx(col), b.cx(col + 2)
    yt, yb = b.pt(col, rt)[1], b.pt(col, rb)[1]
    cx, cy = (x1 + x2) / 2, (yt + yb) / 2
    s = ('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="2" fill="#37474f" '
         'stroke="#222" stroke-width="0.8"/>' % (x1 - 3, yt - 4, x2 - x1 + 6, yb - yt + 8))
    for p in ((x1, yt), (x2, yt), (x1, yb), (x2, yb)):
        s += _end(p, "#b0bec5")
    s += ('<text x="%.1f" y="%.1f" font-size="6" font-weight="bold" text-anchor="middle" '
          'fill="#fff" dominant-baseline="central">%s</text>' % (cx, cy, label))
    return s, (x1 - 9, yt - 2)


def buzzer(col, board=None):
    b = board or BB
    xt, yt = b.pt(col, "f")
    _, yb = b.pt(col, "e")
    cy = (yt + yb) / 2
    s = ('<circle cx="%.1f" cy="%.1f" r="22" fill="#212121" fill-opacity="0.88" stroke="#000"/>'
         '<circle cx="%.1f" cy="%.1f" r="3" fill="#555"/>' % (xt, cy, xt, cy))
    s += _end((xt, yt), "#bbb") + _end((xt, yb), "#bbb")
    s += ('<text x="%.1f" y="%.1f" font-size="9" font-weight="bold" fill="#fff" '
          'text-anchor="middle">+</text>' % (xt + 9, cy - 8))
    s += ('<text x="%.1f" y="%.1f" font-size="6.5" font-weight="bold" fill="#fff" '
          'text-anchor="middle">buzzer</text>' % (xt, cy + 13))
    return s, (xt - 14, cy - 14)


def transistor(cols, row, board=None):
    b = board or BB
    xs = [b.cx(c) for c in cols]
    y = b.pt(cols[0], row)[1]
    x1, x2 = xs[0] - 7, xs[-1] + 7
    s = ('<path d="M%.1f,%.1f L%.1f,%.1f A%.1f,%.1f 0 0 0 %.1f,%.1f Z" fill="#212121" '
         'stroke="#000"/>' % (x1, y + 3, x2, y + 3, (x2 - x1) / 2, 13, x1, y + 3))
    s += ('<text x="%.1f" y="%.1f" font-size="5.5" fill="#fff" text-anchor="middle">BC337</text>'
          % ((x1 + x2) / 2, y - 2))
    for x, n in zip(xs, "CBE"):
        s += _end((x, y), "#bbb")
        s += ('<text x="%.1f" y="%.1f" font-size="6.5" font-weight="bold" text-anchor="middle" '
              'fill="#000">%s</text>' % (x, y + 11, n))
    return s, (x1 - 9, y - 12)


def ir_module(cols, row, board=None):
    b = board or BB
    xs = [b.cx(c) for c in cols]
    y = b.pt(cols[0], row)[1]
    s = ('<rect x="%.1f" y="%.1f" width="%.1f" height="22" rx="2" fill="#1a237e" stroke="#000"/>'
         % (xs[0] - 7, y - 26, xs[-1] - xs[0] + 14))
    s += ('<ellipse cx="%.1f" cy="%.1f" rx="6" ry="5" fill="#111" stroke="#666"/>'
          % (xs[1], y - 17))
    for x, n in zip(xs, ("S", "+", "−")):
        s += _end((x, y), "#bbb")
        s += ('<text x="%.1f" y="%.1f" font-size="6.5" font-weight="bold" text-anchor="middle" '
              'fill="#fff">%s</text>' % (x, y - 7, n))
    s += ('<text x="%.1f" y="%.1f" font-size="6.5" font-weight="bold" text-anchor="middle">'
          'IR alıcı</text>' % (xs[1], y - 29))
    return s, (xs[0] - 12, y - 16)


def display_on_board(cols, row, board=None):
    """GMT130 plugged in by its header; the module lies face up over the front half of the board."""
    b = board or BB
    xs = [b.cx(c) for c in cols]
    y = b.pt(cols[0], row)[1]
    cx = (xs[0] + xs[-1]) / 2
    x0, w, y0, h = cx - 55, 110, y - 6, 156
    s = ('<rect x="%.1f" y="%.1f" width="%d" height="%d" rx="4" fill="#263238" '
         'fill-opacity="0.94" stroke="#000"/>' % (x0, y0, w, h))
    s += ('<rect x="%.1f" y="%.1f" width="92" height="92" fill="#0d1b2a" stroke="#546e7a"/>'
          % (cx - 46, y0 + 44))
    s += ('<text x="%.1f" y="%.1f" font-size="8" font-weight="bold" fill="#fff" '
          'text-anchor="middle">GMT130 ekran</text><text x="%.1f" y="%.1f" font-size="6.5" '
          'fill="#cfd8dc" text-anchor="middle">yüzü yukarı · 240×240</text>'
          % (cx, y0 + 88, cx, y0 + 100))
    for x, name in zip(xs, DISPLAY_PINS):
        s += ('<rect x="%.1f" y="%.1f" width="5" height="5" fill="#e0b84a" stroke="#7a5d10" '
              'stroke-width="0.5"/>' % (x - 2.5, y - 2.5))
        s += ('<text x="%.1f" y="%.1f" font-size="5.5" fill="#fff" text-anchor="end" '
              'transform="rotate(-90 %.1f %.1f)">%s</text>' % (x + 2, y0 + 30, x + 2, y0 + 30, name))
    return s, (x0 - 10, y0 + 40)


def esp32():
    x0, x1 = SB.cx(1) - 15, SB.cx(22) + 26
    yt, yb = SB.pt(1, "j")[1] + 4, SB.pt(1, "a")[1] - 4
    s = ('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="3" fill="#1f2a3a" '
         'stroke="#000"/>' % (x0, yt, x1 - x0, yb - yt))
    s += ('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" fill="#b0b7bf" stroke="#666"/>'
          % (x0 + 2, yt + 18, 88, yb - yt - 36))
    s += ('<rect x="%.1f" y="%.1f" width="14" height="%.1f" fill="#c9a227" opacity="0.5"/>'
          % (x0 + 2, yt + 18, yb - yt - 36))
    s += ('<text x="%.1f" y="%.1f" font-size="8" font-weight="bold" text-anchor="middle">'
          'ESP32-S3</text><text x="%.1f" y="%.1f" font-size="7" text-anchor="middle">N16R8'
          '</text>' % (x0 + 52, (yt + yb) / 2 - 2, x0 + 52, (yt + yb) / 2 + 8))
    s += ('<text x="%.1f" y="%.1f" font-size="6" text-anchor="middle" transform="rotate(-90 '
          '%.1f %.1f)">anten</text>' % (x0 + 9, (yt + yb) / 2, x0 + 9, (yt + yb) / 2))
    for i, ly in enumerate((yt + 24, yb - 32)):
        s += ('<rect x="%.1f" y="%.1f" width="14" height="10" rx="2" fill="#9e9e9e" '
              'stroke="#444"/>' % (x1 - 12, ly - 2))
    s += ('<text x="%.1f" y="%.1f" font-size="6" fill="#fff" text-anchor="middle">2× USB-C</text>'
          % (x1 - 30, (yt + yb) / 2 + 3))
    for i in range(22):
        c = i + 1
        for hdr, row, ty in ((J1, "b", yb - 12), (J3, "i", yt + 13)):
            px, py = SB.pt(c, row)
            s += ('<rect x="%.1f" y="%.1f" width="5" height="5" fill="#e0b84a" stroke="#7a5d10" '
                  'stroke-width="0.5"/>' % (px - 2.5, py - 2.5))
            name = hdr[i]
            col = "#ff8a80" if name in ("3V3", "5V") else ("#bdbdbd" if name == "G" else "#fff")
            s += ('<text x="%.1f" y="%.1f" font-size="5.2" fill="%s" text-anchor="middle">%s'
                  '</text>' % (px, ty, col, name))
    s += ('<text x="%.1f" y="%.1f" font-size="7" font-weight="bold" fill="#fff">J3</text>'
          % (x1 - 17, yt + 13))
    s += ('<text x="%.1f" y="%.1f" font-size="7" font-weight="bold" fill="#fff">J1</text>'
          % (x1 - 17, yb - 11))
    return s, (x0 + 52, yt + 30)


def free_holes():
    s = ""
    for c in range(1, 23):
        for r in ("a", "j"):
            p = SB.pt(c, r)
            s += ('<circle cx="%.1f" cy="%.1f" r="4" fill="none" stroke="#f9a825" '
                  'stroke-width="1.6"/>' % p)
    return s, (SB.cx(11), SB.pt(1, "a")[1] + 12)


def usb_cable():
    x = SB.cx(22) + 26
    y = SB.pt(1, "h")[1] + 6
    s = ('<path d="M%.1f,%.1f L%.1f,%.1f" stroke="#555" stroke-width="6" stroke-linecap="round"/>'
         % (x, y, SB.x + SB.w + 8, y))
    s += ('<text x="%.1f" y="%.1f" font-size="7" font-weight="bold">USB → bilgisayar</text>'
          % (x + 4, y - 6))
    return s, (x + 20, y + 10)


class Module:
    def __init__(self, x, w, title, pins, fill):
        self.x, self.w, self.title, self.pins, self.fill = x, w, title, pins, fill
        n = len(pins)
        x0 = x + (w - (n - 1) * P) / 2
        self.px = {name: x0 + i * P for i, name in enumerate(pins)}

    def pin(self, name):
        return (self.px[name], MOD_PIN_Y)

    def svg(self):
        top = 60
        s = ('<rect x="%.1f" y="%d" width="%.1f" height="%d" rx="4" fill="%s" stroke="#000"/>'
             % (self.x, top, self.w, MOD_PIN_Y - top - 4, self.fill))
        s += ('<text x="%.1f" y="%d" font-size="8" font-weight="bold" text-anchor="middle">%s'
              '</text>' % (self.x + self.w / 2, top - 4, self.title))
        for name, px in self.px.items():
            s += ('<rect x="%.1f" y="%.1f" width="5" height="8" fill="#e0b84a" stroke="#7a5d10" '
                  'stroke-width="0.5"/>' % (px - 2.5, MOD_PIN_Y - 6))
            s += ('<text x="%.1f" y="%.1f" font-size="6" fill="#fff" text-anchor="start" '
                  'transform="rotate(-90 %.1f %.1f)">%s</text>'
                  % (px + 2, MOD_PIN_Y - 10, px + 2, MOD_PIN_Y - 10, html.escape(name)))
        return s


SDMOD = Module(380, 122, "HW-203 SD modülü",
               ["GND", "3V3", "5V", "CS", "MOSI", "SCK", "MISO", "GND2"], "#0d47a1")
RC522 = Module(530, 132, "RC522", ["SDA", "SCK", "MOSI", "MISO", "IRQ", "GND", "RST", "3.3V"],
               "#1b5e20")


def module_svg(mod):
    def f():
        return mod.svg(), (mod.x + mod.w / 2, 84)
    return f


# Wire routes ----------------------------------------------------------------------------------
def sb_to_bb(p1, p2, color):
    return bez(p1, p2, (p1[0], p1[1] + 48), (p2[0], min(p2[1] - 55, BB.y - 6)), color)


def mod_to_sb(pin, hole, color):
    return bez(hole, pin, (hole[0], hole[1] + 62), (pin[0], pin[1] + 30), color, fem2=True)


def mod_to_bb(pin, p2, color):
    return bez(p2, pin, (p2[0], min(p2[1] - 35, BB.y - 4)), (pin[0], pin[1] + 26), color,
               fem2=True)


def j3_route(hole, lane, dest, color, to_module=False):
    """J3 holes face away from the big board: the wire goes up, right, down a lane."""
    ytop = 8 + 3 * lane
    xl = SB.x + SB.w + 5 + 3 * lane
    pts = [hole, (hole[0], ytop), (xl, ytop)]
    if to_module:
        ylow = 220 + 3 * lane
        pts += [(xl, ylow), (dest[0], ylow), dest]
        return ortho(pts, color, fem_end=True)
    ylow = 240 + 3 * lane
    pts += [(xl, ylow), (dest[0], ylow), dest]
    return ortho(pts, color)


def jumper(p1, p2, color, bulge=(0, -6)):
    ctl = ((p1[0] + p2[0]) / 2 + bulge[0], (p1[1] + p2[1]) / 2 + bulge[1])
    return quad(p1, p2, ctl, color)


# ---------------------------------------------------------------------------------------------
# The build: every drawn thing, its stage, and the step text that goes with it
# ---------------------------------------------------------------------------------------------
RED, BLK, ORG = "#d32f2f", "#212121", "#ef6c00"
COLNAME = {RED: "kırmızı", BLK: "siyah", ORG: "turuncu", "#2e7d32": "yeşil",
           "#e6a700": "sarı", "#7b1fa2": "mor", "#1565c0": "mavi", "#0288d1": "açık mavi",
           "#00897b": "turkuaz", "#c2185b": "pembe", "#6d4c41": "kahverengi",
           "#3949ab": "lacivert", "#00838f": "camgöbeği", "#9e9d24": "zeytin yeşili",
           "#ad1457": "bordo", "#455a64": "gri"}

ELEMENTS = []   # dicts: stage, draw (callable -> (svg, badge)), layer, step (html) | None


def add(stage, draw, step=None, layer=1, frm=None, to=None, kind=None):
    ELEMENTS.append({"stage": stage, "draw": draw, "step": step, "layer": layer,
                     "frm": frm, "to": to, "kind": kind})


def sbname(gpio=None, header=None, pin=None, label=None):
    if header is None:
        header, pin = header_of(gpio)
    side = "alt kenar, dış delik (a%d)" % pin if header == "J1" else "üst kenar, dış delik (j%d)" % pin
    what = label or ("GPIO%d" % gpio)
    return "ESP32 <b>%s</b> pini (%s-%d) — küçük board, <b>%d. sütun</b>, %s" % (
        what, header, pin, pin, side)


def bbname(col, row):
    if row in ("T+", "T-", "B+", "B-"):
        rail = {"T+": "üst <b>kırmızı (+) ray = 3V3</b>", "T-": "üst <b>mavi (−) ray = GND</b>",
                "B+": "alt <b>kırmızı (+) ray = 5V</b>", "B-": "alt <b>mavi (−) ray = GND</b>"}[row]
        return "büyük board, %s, %d. sütun hizası" % (rail, col)
    half = "üst yarı" if row in UPPER else "alt yarı"
    return "büyük board, <b>%d. sütun, %s</b> (%s%d)" % (col, half, row, col)


def wire_step(frm, to, color, kind):
    return "%s → %s. <span class='sw' style='background:%s'></span> %s, %s kablo." % (
        frm, to, color, COLNAME[color], kind)


# Stage 1 — rails ------------------------------------------------------------------------------
add(1, lambda: jumper(BB.pt(26, "T-"), BB.pt(26, "B-"), BLK, (14, 0)),
    "Üst mavi (−) rayı alt mavi (−) raya bağla: <b>26. sütun</b> hizasında, üstteki − ray "
    "deliğinden alttaki − ray deliğine uzun siyah kablo (iki GND rayı birleşir).",
    frm="üst − ray, 26. sütun", to="alt − ray, 26. sütun", kind="E-E")

# Stage 2 — ESP32 ------------------------------------------------------------------------------
add(2, esp32, None, layer=2)
add(2, free_holes, None, layer=4)

# Stage 3 — USB --------------------------------------------------------------------------------
add(3, usb_cable, None, layer=4)

# Stage 4 — power ------------------------------------------------------------------------------
for hdr, pin, label, dest, color in (("J1", 1, "3V3", BB.pt(1, "T+"), RED),
                                     ("J1", 22, "G (GND)", BB.pt(22, "T-"), BLK),
                                     ("J1", 21, "5V", BB.pt(20, "B+"), ORG)):
    frm = sbname(header=hdr, pin=pin, label=label)
    to = bbname({1: 1, 22: 22, 21: 20}[pin], {1: "T+", 22: "T-", 21: "B+"}[pin])
    p1 = esp_hole(None, hdr, pin)
    add(4, (lambda p1=p1, dest=dest, color=color: sb_to_bb(p1, dest, color)),
        wire_step(frm, to, color, "erkek-erkek"), layer=3, frm=frm, to=to, kind="E-E")


# Stage 5 — status LED -------------------------------------------------------------------------
def stage_wire(stage, gpio, dest_col, dest_row, color, label=None):
    p1, p2 = esp_hole(gpio), BB.pt(dest_col, dest_row)
    frm, to = sbname(gpio, label=label), bbname(dest_col, dest_row)
    if header_of(gpio)[0] == "J3":
        lane = {47: 0, 48: 1, 21: 2}[gpio]
        draw = lambda: j3_route(p1, lane, p2, color)
    else:
        draw = lambda: sb_to_bb(p1, p2, color)
    add(stage, draw, wire_step(frm, to, color, "erkek-erkek"), layer=3, frm=frm, to=to,
        kind="E-E")


YEL = "#e6a700"
stage_wire(5, GPIO["led_status"], 28, "e", YEL)
add(5, lambda: resistor(BB.pt(28, "c"), BB.pt(31, "c"), "330 Ω"),
    "<b>330 Ω</b> direnç (turuncu-turuncu-kahverengi): bir bacağı <b>28. sütun alt yarı (c28)</b>, "
    "öbürü <b>31. sütun alt yarı (c31)</b>. Direncin yönü yoktur.",
    frm="330 Ω", to="c28 ↔ c31", kind="direnç")
add(5, lambda: led(BB.pt(31, "e"), BB.pt(32, "e"), "#ffeb3b", "LED"),
    "LED: <b>uzun bacak (+, anot) 31. sütun (e31)</b>, <b>kısa bacak (−, katot) 32. sütun (e32)"
    "</b>. LED'in kenarındaki düz taraf kısa bacak tarafıdır.",
    frm="LED", to="anot e31, katot e32", kind="LED")
add(5, lambda: jumper(BB.pt(32, "a"), BB.pt(32, "B-"), BLK, (6, 0)),
    "Kısa siyah kablo: <b>32. sütun alt yarı (a32)</b> → hemen altındaki <b>mavi (−) ray</b>.",
    frm="a32", to="alt − ray (GND)", kind="E-E")

# Stage 6 — buzzer -----------------------------------------------------------------------------
PUR = "#7b1fa2"
stage_wire(6, GPIO["buzzer"], 37, "j", PUR)
add(6, lambda: resistor(BB.pt(37, "i"), BB.pt(40, "i"), "100 Ω"),
    "<b>100 Ω</b> direnç (kahverengi-siyah-kahverengi): <b>i37</b> ile <b>i40</b> arasına "
    "(ikisi de üst yarı).", frm="100 Ω", to="i37 ↔ i40", kind="direnç")
add(6, lambda: buzzer(40),
    "Pasif buzzer: <b>+ bacağı üst yarıda f40</b>, <b>öbür bacağı alt yarıda e40</b> — buzzer "
    "ortadaki oluğun tam üstüne oturur. (+ işareti gövdenin üstünde veya uzun bacak.)",
    frm="buzzer", to="+ f40, − e40", kind="buzzer", layer=2)
add(6, lambda: jumper(BB.pt(40, "a"), BB.pt(40, "B-"), BLK, (6, 0)),
    "Kısa siyah kablo: <b>a40</b> → alttaki <b>mavi (−) ray</b>.",
    frm="a40", to="alt − ray (GND)", kind="E-E")

# Stage 7 — buttons: a D-pad on the left (UP and DOWN inside a half), OK and BACK on the right --
GRN = "#2e7d32"
BUTTON_AT = {"UP": (5, "upper"), "DOWN": (5, "lower"), "LEFT": (2, "straddle"),
             "RIGHT": (8, "straddle"), "OK": (13, "straddle"), "BACK": (17, "straddle")}
for name, gpio in KEYS:
    c, place = BUTTON_AT[name]
    rt, rb = BUTTON_ROWS[place]
    legs = "%s%d, %s%d, %s%d, %s%d" % (rt, c, rt, c + 2, rb, c, rb, c + 2)
    if place == "straddle":
        text = ("<b>%s</b> butonu oluğun üstüne: bacakları <b>%s</b> (ikisi üst, ikisi alt yarıda)."
                % (name, legs))
    else:
        half = "üst" if place == "upper" else "alt"
        text = ("<b>%s</b> butonu <b>%s yarıya</b> (oluğa değil): bacakları <b>%s</b>. Takmadan "
                "önce multimetreyle bak: <b>basmadan bip veren iki bacak aynı sütuna</b> (biri %s, "
                "biri %s sırası) gelmeli; gelmiyorsa butonu 90° çevir." % (name, half, legs, rt, rb))
    add(7, (lambda c=c, name=name, place=place: button(c, name, place)), text,
        frm="%s butonu" % name, to=legs, kind="buton", layer=2)
    sig_row, gnd_row, rail = {"straddle": ("j", "a", "B-"), "upper": ("j", "j", "T-"),
                              "lower": ("a", "a", "B-")}[place]
    if place == "lower":
        # NOTE: a wire straight down to a5 would lie over UP and DOWN; this one goes round the
        # board's left end and comes in along row a.
        p1, p2 = esp_hole(gpio), BB.pt(c, "a")
        yl = BB.pt(1, "a")[1] + 6
        xl = BB.cx(1) - 11
        frm, to = sbname(gpio, label="GPIO%d (%s)" % (gpio, name)), bbname(c, "a")
        add(7, (lambda p1=p1, p2=p2, yl=yl, xl=xl: ortho(
                [p1, (p1[0], BB.y - 8), (xl, BB.y - 8), (xl, yl), (p2[0], yl), p2], GRN)),
            wire_step(frm, to, GRN, "erkek-erkek") + " Kabloyu butonların üstünden değil, "
            "board'un sol ucundan dolaştır.", layer=3, frm=frm, to=to, kind="E-E")
    else:
        stage_wire(7, gpio, c, sig_row, GRN, label="GPIO%d (%s)" % (gpio, name))
    rail_txt = "üstteki" if rail == "T-" else "alttaki"
    add(7, (lambda c=c, gnd_row=gnd_row, rail=rail: jumper(
            BB.pt(c + 2, gnd_row), BB.pt(c + 2, rail), BLK, (6, 0))),
        "Kısa siyah kablo: <b>%s%d</b> → %s <b>mavi (−) ray</b> (%s butonunun GND'si)." % (
            gnd_row, c + 2, rail_txt, name),
        frm="%s%d" % (gnd_row, c + 2), to="%s − ray (GND)" % rail_txt.replace("teki", ""),
        kind="E-E")


# Stage 8 — display (module on the table, female-male wires) ------------------------------------
def mod_wire(stage, mod, pin, color, *, gpio=None, bb=None, lane=None):
    pp = mod.pin(pin)
    mname = "%s <b>%s</b> pini" % (mod.title, html.escape(pin))
    if gpio is not None:
        hole = esp_hole(gpio)
        to = sbname(gpio)
        if header_of(gpio)[0] == "J3":
            draw = lambda: j3_route(hole, lane, pp, color, to_module=True)
        else:
            draw = lambda: mod_to_sb(pp, hole, color)
    else:
        col, row = bb
        to = bbname(col, row)
        draw = lambda: mod_to_bb(pp, BB.pt(col, row), color)
    add(stage, draw, wire_step(mname, to, color, "dişi-erkek (dişi ucu modüle)"), layer=3,
        frm=mname, to=to, kind="D-E")


DCOL = {name: 57 + i for i, name in enumerate(DISPLAY_PINS)}
add(8, lambda: display_on_board([DCOL[n] for n in DISPLAY_PINS], "f"),
    "Ekranı tak: pinleri büyük board'un <b>üst yarısının en alt sırasına, f57 … f63</b> (oluğun "
    "hemen arkası; soldan GND, VCC, SCL, SDA, RES, DC, BLK). Ekranın yüzü yukarı bakar, gövdesi "
    "oluğun ve alt yarının üstüne yatar; ön kenardan 1 cm'den az taşar.",
    frm="GMT130 ekran", to="f57 … f63", kind="modül", layer=2)
add(8, lambda: jumper(BB.pt(DCOL["GND"], "j"), BB.pt(DCOL["GND"], "T-"), BLK, (-6, 0)),
    "Kısa siyah kablo: <b>j57</b> (ekran GND) → üstteki <b>mavi (−) ray = GND</b> (kenardaki "
    "dış ray; kırmızı rayın üstünden atlar).",
    frm="j57", to="üst − ray (GND)", kind="E-E")
add(8, lambda: jumper(BB.pt(DCOL["VCC"], "j"), BB.pt(DCOL["VCC"], "T+"), RED, (6, 0)),
    "Kısa kırmızı kablo: <b>j58</b> (ekran VCC) → hemen üstündeki <b>kırmızı (+) ray = 3V3</b>.", frm="j58", to="üst + ray (3V3)", kind="E-E")
stage_wire(8, GPIO["tft_sclk"], DCOL["SCL"], "i", "#1565c0", label="GPIO10 (ekran SCL)")
stage_wire(8, GPIO["tft_mosi"], DCOL["SDA"], "i", "#0288d1", label="GPIO3 (ekran SDA)")
stage_wire(8, GPIO["tft_rst"], DCOL["RES"], "i", "#455a64", label="GPIO14 (ekran RES)")
stage_wire(8, GPIO["tft_dc"], DCOL["DC"], "i", "#6d4c41", label="GPIO9 (ekran DC)")
stage_wire(8, GPIO["tft_bl"], DCOL["BLK"], "i", "#9e9d24", label="GPIO21 (ekran BLK)")

# Stage 9 — SD (SPI2 junction on the big board) -------------------------------------------------
TEAL, PINK, BRN = "#00897b", "#c2185b", "#6d4c41"
stage_wire(9, GPIO["sclk"], 44, "j", TEAL, label="GPIO12 (SCK)")
stage_wire(9, GPIO["mosi"], 46, "j", PINK, label="GPIO11 (MOSI)")
stage_wire(9, GPIO["miso"], 48, "j", BRN, label="GPIO13 (MISO)")
add(9, module_svg(SDMOD), None, layer=2)
mod_wire(9, SDMOD, "GND", BLK, bb=(42, "T-"))
mod_wire(9, SDMOD, "5V", ORG, bb=(47, "B+"))
mod_wire(9, SDMOD, "CS", "#3949ab", gpio=GPIO["sd_cs"])
mod_wire(9, SDMOD, "MOSI", PINK, bb=(46, "i"))
mod_wire(9, SDMOD, "SCK", TEAL, bb=(44, "i"))
mod_wire(9, SDMOD, "MISO", BRN, bb=(48, "i"))

# Stage 10 — RC522 ------------------------------------------------------------------------------
add(10, module_svg(RC522), None, layer=2)
mod_wire(10, RC522, "SDA", "#00838f", gpio=GPIO["nfc_spi_cs"], lane=3)
mod_wire(10, RC522, "SCK", TEAL, bb=(44, "h"))
mod_wire(10, RC522, "MOSI", PINK, bb=(46, "h"))
mod_wire(10, RC522, "MISO", BRN, bb=(48, "h"))
mod_wire(10, RC522, "GND", BLK, bb=(54, "T-"))
mod_wire(10, RC522, "RST", "#ad1457", gpio=GPIO["nfc_spi_rst"], lane=4)
mod_wire(10, RC522, "3.3V", RED, bb=(55, "T+"))

# Stage 11 — IR receiver module -----------------------------------------------------------------
add(11, lambda: ir_module((50, 51, 52), "f"),
    "IR alıcı modülünü büyük board'a tak: pinleri <b>50, 51, 52. sütunlarda, üst yarının en alt "
    "sırasında (f)</b>. Şekildeki sıra S, +, − (soldan). Senin modülünde sıra farklıysa her pini "
    "yazısına göre bağla: <b>S</b> GPIO48'e, <b>+</b> 3V3'e, <b>−</b> GND'ye.",
    frm="IR alıcı modülü", to="f50 f51 f52", kind="modül", layer=2)
stage_wire(11, GPIO["ir_rx"], 50, "j", "#6d4c41", label="GPIO48 (IR_RX)")
add(11, lambda: jumper(BB.pt(51, "i"), BB.pt(51, "T+"), RED, (-8, 0)),
    "Kısa kırmızı kablo: <b>i51</b> → üstteki <b>kırmızı (+) ray = 3V3</b>.",
    frm="i51", to="üst + ray (3V3)", kind="E-E")
add(11, lambda: jumper(BB.pt(52, "i"), BB.pt(52, "T-"), BLK, (8, 0)),
    "Kısa siyah kablo: <b>i52</b> → üstteki <b>mavi (−) ray = GND</b>.",
    frm="i52", to="üst − ray (GND)", kind="E-E")

# Stage 12 — IR transmitter ---------------------------------------------------------------------
add(12, lambda: transistor((48, 49, 50), "c"),
    "<b>BC337-40</b> transistör: yazılı düz yüzü <b>sana bakarken</b> bacakları soldan sağa "
    "<b>C, B, E</b> → <b>c48, c49, c50</b>.",
    frm="BC337", to="C c48, B c49, E c50", kind="transistör", layer=2)
add(12, lambda: resistor(BB.pt(49, "e"), BB.pt(53, "e"), "1 kΩ", label_dy=-6),
    "<b>1 kΩ</b> direnç (kahverengi-siyah-kırmızı): <b>e49 ↔ e53</b>.",
    frm="1 kΩ", to="e49 ↔ e53", kind="direnç")
add(12, lambda: resistor(BB.pt(49, "a"), BB.pt(49, "B-"), "10 kΩ", label_dy=4),
    "<b>10 kΩ</b> direnç (kahverengi-siyah-turuncu): bir bacağı <b>a49</b>, öbürü hemen altındaki "
    "<b>mavi (−) ray</b>.", frm="10 kΩ", to="a49 ↔ alt − ray", kind="direnç")
add(12, lambda: jumper(BB.pt(50, "a"), BB.pt(51, "B-"), BLK, (6, 0)),
    "Kısa siyah kablo: <b>a50</b> (emiter) → alttaki <b>mavi (−) ray</b>.",
    frm="a50", to="alt − ray (GND)", kind="E-E")
add(12, lambda: led(BB.pt(47, "e"), BB.pt(48, "e"), "#b3e5fc", "IR LED"),
    "<b>IR LED</b> (şeffaf/mavimsi): <b>uzun bacak (+) e47</b>, <b>kısa bacak (−) e48</b>. "
    "LED'in ucu board'un dışına baksın (bacakları hafif bükebilirsin).",
    frm="IR LED", to="anot e47, katot e48", kind="LED")
add(12, lambda: resistor(BB.pt(47, "a"), BB.pt(45, "B+"), "33 Ω", label_dy=-2),
    "<b>33 Ω</b> direnç (turuncu-turuncu-siyah): bir bacağı <b>a47</b>, öbürü alttaki "
    "<b>kırmızı (+) ray = 5V</b> (45. sütun hizası; mavi rayın üstünden atlar).",
    frm="33 Ω", to="a47 ↔ alt + ray (5V)", kind="direnç")
stage_wire(12, GPIO["ir_tx"], 53, "c", "#ad1457", label="GPIO47 (IR_TX)")


# ---------------------------------------------------------------------------------------------
# Rendering
# ---------------------------------------------------------------------------------------------
def scene(stage, fade=True):
    """Everything up to `stage`; earlier stages faded, the current one numbered."""
    layers = {k: [] for k in range(5)}
    badges = []
    n = 0
    for e in ELEMENTS:
        if e["stage"] > stage:
            continue
        svg, bxy = e["draw"]()
        cur = e["stage"] == stage or not fade
        if not cur:
            svg = '<g opacity="0.28">%s</g>' % svg
        layers[e["layer"]].append(svg)
        if e["stage"] == stage and fade and e["step"]:
            n += 1
            badges.append('<g><circle cx="%.1f" cy="%.1f" r="6.2" fill="#fff" stroke="#c62828" '
                          'stroke-width="1.6"/><text x="%.1f" y="%.1f" font-size="7.5" '
                          'font-weight="bold" text-anchor="middle" fill="#c62828" '
                          'dominant-baseline="central">%d</text></g>'
                          % (bxy[0], bxy[1], bxy[0], bxy[1], n))
    body = SB.svg() + BB.svg()
    for k in range(5):
        body += "".join(layers[k])
    return body + "".join(badges)


def svg_doc(body, view, cls="fig"):
    return ('<svg xmlns="http://www.w3.org/2000/svg" viewBox="%d %d %d %d" class="%s" '
            'font-family="Helvetica, Arial, sans-serif">%s</svg>' % (view + (cls, body)))


def steps_of(stage):
    return [e for e in ELEMENTS if e["stage"] == stage and e["step"]]


def bb_explainer():
    b = Board(20, 22, 14, "Breadboard'un içi (yukarıdan, şematik)", swap_top=True)
    s = b.svg()
    hl = []
    for col, half, color in ((4, UPPER, "#43a047"), (4, LOWER, "#fb8c00"), (9, UPPER, "#8e24aa")):
        y1 = b.pt(col, half[0])[1] - 5
        y2 = b.pt(col, half[-1])[1] + 5
        hl.append('<rect x="%.1f" y="%.1f" width="10" height="%.1f" rx="3" fill="%s" '
                  'fill-opacity="0.35" stroke="%s" stroke-width="1.5"/>'
                  % (b.cx(col) - 5, y1, y2 - y1, color, color))
    for r, color in (("T+", "#d32f2f"), ("T-", "#1e5aa8")):
        y = b.pt(1, r)[1]
        hl.append('<rect x="%.1f" y="%.1f" width="%.1f" height="9" rx="3" fill="%s" '
                  'fill-opacity="0.25" stroke="%s"/>' % (b.cx(1) - 5, y - 4.5,
                                                         b.cx(14) - b.cx(1) + 10, color, color))
    s += "".join(hl)
    tx = b.x + b.w + 14
    notes = [
        (36, "#d32f2f", "Raylar: kırmızı (+) ve mavi (−) çizgili sıralar boydan boya bağlıdır."),
        (52, "#1e5aa8", "j tarafında + ray içte (j'nin yanında), − ray dışta. Raylar bölünmez."),
        (80, "#2e7d32", "Yeşil: aynı numaralı sütunun ÜST yarısındaki 5 delik (j-i-h-g-f) "
         "birbirine bağlı."),
        (98, "#6a1b9a", "Mor: komşu sütun (9) ayrı bir gruptur — bağlı değil."),
        (118, "#444", "Ortadaki oluk iki yarıyı ayırır: üst ve alt yarı BAĞLI DEĞİL."),
        (140, "#e65100", "Turuncu: aynı sütunun ALT yarısı (e-d-c-b-a) ayrı bir grup."),
    ]
    for y, color, t in notes:
        s += ('<text x="%.1f" y="%.1f" font-size="9" fill="%s">%s</text>'
              % (tx, y, color, html.escape(t)))
    return svg_doc(s, (0, 0, 740, 212))


RAIL_ORDER = ("Rayların sırasına bak: <b>j tarafında (üstte) + ray içte</b>, j sırasının hemen "
              "yanında; <b>− ray dışta</b>, kenarda. Şekillerdeki sıra da böyledir. Raylar ortada "
              "bölünmez, uçtan uca iletkendir; köprü kablosu gerekmez.")
RAIL_TROUBLE = ("1. ↔ 60. sütun arasında bip yoksa rayın ortası bölünmüştür: aynı rayın 30. ve 34. "
                "sütun deliklerini kısa bir kabloyla birleştir (köprü). + ile − arasında bip varsa "
                "rayda bir tel ya da parça kalmıştır; board'u boşaltıp tekrar ölç.")

STAGES = [
    dict(n=1, title="Breadboard'ları yerleştir ve rayları hazırla",
         need="Büyük (830) ve küçük (400) breadboard · 1 uzun erkek-erkek kablo · "
              "kâğıt bant ve kalem · multimetre",
         pre=["Büyük board'u önüne, uzun kenarı sana paralel koy; sütun numaraları (1, 5, 10 … 60) "
              "<b>soldan sağa</b> okunsun.",
              "Küçük board'u büyük board'un <b>arkasına</b> (senden uzak tarafa) koy, sol kenarları "
              "aynı hizada olsun. Arada 1–2 cm boşluk kalabilir. Alttaki yapışkan bantları açma.",
              RAIL_ORDER,
              "Büyük board'un raylarını bantla etiketle: <b>üst kırmızı (+) = 3V3</b>, <b>üst mavi "
              "(−) = GND</b>, <b>alt kırmızı (+) = 5V</b>, <b>alt mavi (−) = GND</b>. Bu kılavuzun "
              "en önemli etiketi budur: 3V3 ile 5V'u asla karıştırma."],
         post=["Küçük board'un raylarını bu kurulumda hiç kullanmıyoruz; boş kalacaklar."],
         check="USB hiçbir yere bağlı değil. Multimetreyi <b>süreklilik (bip)</b> konumuna al: "
               "üst − ray 1. sütun ↔ alt − ray 60. sütun <b>bip</b>; üst + ray 1. sütun ↔ üst + ray "
               "60. sütun <b>bip</b>; alt + ray 1. ↔ 60. sütun <b>bip</b>; üst + ray ↔ alt + ray "
               "<b>bip YOK</b>; + ray ↔ − ray <b>bip YOK</b>.",
         trouble=RAIL_TROUBLE,
         zoom=(20, 246, 330, 202)),
    dict(n=2, title="ESP32'yi küçük board'a tak",
         need="ESP32-S3 N16R8 kartı (pin başlıkları lehimli) · küçük board",
         pre=["Kartı tanı: bir ucunda gümüş metal kutu ve anten, öbür ucunda iki USB-C portu var. "
              "Uzun kenarlarda birer pin sırası var: <b>J1</b> ve <b>J3</b>.",
              "Kartı çip yukarı bakacak, <b>metal kutu (anten) SOLDA, USB portları SAĞDA</b> olacak "
              "şekilde tut. Sana yakın (alt) kenardaki sıra <b>J1</b>'dir: soldan ilk iki pinin "
              "yanında <b>3V3</b> yazar. Uzak (üst) kenardaki sıra <b>J3</b>: soldan ilk pin "
              "<b>G</b> (GND).",
              "Kartı küçük board'un ortasındaki oluğun üstüne getir: soldaki ilk pinler "
              "<b>1. sütuna</b>, J1 pinleri <b>alt yarının b sırasına</b>, J3 pinleri <b>üst yarının "
              "i sırasına</b> denk gelsin. Böylece J1 pinleri 1–22. sütunlarda olur: "
              "<b>J1-N pini N. sütunda</b>. Bu kural bütün kılavuzu kolaylaştırır.",
              "Tüm pinler deliklerin tam üstündeyken iki başparmağınla kartın iki ucuna eşit ve "
              "yavaşça bastır. Sert gelebilir. Kartı sallama; pin bükülürse çıkar, düzelt, tekrar "
              "dene."],
         post=["Sarı halkalı delikler (alt kenarda a1…a22, üst kenarda j1…j22) her pinin <b>tek "
               "boş deliğidir</b>. ESP32'ye giden her kablo bu deliklerden birine takılır."],
         check="Alt kenarda her pinin dışında 1 boş delik (a sırası), üst kenarda 1 boş delik "
               "(j sırası) görünüyor. 1. sütunda 3V3, 21. sütunda 5V, 22. sütunda G yazan pinler "
               "alt kenarda.",
         trouble="Bir kenarda hiç boş delik kalmıyorsa kartın bu board için bir sıra geniştir. O "
                 "zaman kartı board'a takma: masaya koy, bu kılavuzda <i>küçük board, N. sütun</i> "
                 "diye geçen her bağlantıyı dişi-erkek kabloyla doğrudan kartın aynı pinine yap. "
                 "Geri kalan her şey aynıdır.",
         zoom=(22, 0, 360, 228)),
    dict(n=3, title="Firmware'i yükle (henüz hiçbir şey bağlı değil)",
         need="USB-C <b>veri</b> kablosu (yalnız şarj kablosu olmasın) · bilgisayar",
         pre=["Kabloyu kartın <b>UART</b> yazan USB-C portuna tak (bazı kopya kartlarda <b>COM</b> "
              "yazar). Kartın kırmızı güç LED'i yanar.",
              "Bilgisayarda firmware'i derle ve yükle (komutlar aşağıda)."],
         cmds=True,
         post=["Yükleme ve test bitince <b>USB kablosunu çıkar</b>. Bundan sonra her aşamada sıra "
               "hep aynı: <b>USB çıkar → parçaları tak → kontrol et → USB tak → test et</b>."],
         check="Konsolda <code>boot: akn-one …</code> satırları, kart adı <code>devkitc1-kit</code>, "
               "<code>boot: ui_ready in … ms</code>; reset döngüsü yok. <code>storage: no card</code> "
               "ve NFC'nin bulunamadığını söyleyen satır şu an normaldir.",
         trouble="<i>Failed to connect</i>: BOOT düğmesini basılı tut, RST'ye bir kez bas, BOOT'u "
                 "bırak, yükleme komutunu tekrar çalıştır. Port görünmüyorsa başka kablo dene "
                 "(çoğu sorun şarj kablosudur).",
         zoom=(22, 0, 360, 228)),
    dict(n=4, title="Güç kabloları: 3V3, GND, 5V",
         need="3 erkek-erkek kablo (kırmızı, siyah, turuncu) · multimetre",
         pre=["USB takılı değil."],
         post=[],
         check="USB'yi tak. Multimetre <b>DC V (20 V)</b>: siyah prob − raya, kırmızı prob üst + "
               "raya → <b>3,20–3,40 V</b> (1. ve 60. sütun hizasında ayrı ayrı ölç). Alt + ray → "
               "<b>4,6–5,2 V</b>. Kart ısınmıyor. Sonra USB'yi çıkar.",
         trouble="0 V ise kablo yanlış deliğe takılı (pinin yanındaki boş deliğe değil). Kart "
                 "ısınıyor veya güç LED'i sönüyorsa hemen USB'yi çek: 3V3/5V kablosu bir − raya "
                 "gitmiş olabilir.",
         zoom=(22, 134, 330, 312)),
    dict(n=5, title="Durum LED'i",
         need="5 mm LED · 330 Ω direnç · 2 erkek-erkek kablo",
         pre=["USB takılı değil."],
         post=[],
         check="USB'yi tak: LED saniyede bir yanıp söner (kalp atışı).",
         trouble="Hiç yanmıyorsa LED ters takılıdır (uzun bacak 31. sütunda olmalı) — ters LED "
                 "bozulmaz, çevir yeter.",
         zoom=(110, 134, 300, 312)),
    dict(n=6, title="Buzzer (pasif)",
         need="Pasif buzzer · 100 Ω direnç · 2 erkek-erkek kablo · multimetre",
         pre=["Önce buzzer'ı tanı: altında yeşil devre kartı görünüyorsa <b>pasif</b>tir (doğru). "
              "Altı tamamen siyah dolgulu ve üstünde etiket varsa <b>aktif</b>tir — bu kitte "
              "çalışmaz.",
              "Multimetre Ω: iki bacak arası 8–50 Ω ise manyetik tiptir, 100 Ω seri direnç "
              "<b>şart</b>; açık devre (OL) ise piezo tiptir, direnç yine de kalsın."],
         post=[],
         check="Şimdilik ses gelmeyebilir; buzzer'ı butonlar takılınca (Aşama 7) duyacaksın. "
               "Yalnızca bağlantıları şekle göre kontrol et.",
         trouble="Butonlarla birlikte de ses yoksa buzzer aktif tiptir veya 100 Ω ile buzzer aynı "
                 "sütunda (40) değildir.",
         zoom=(150, 134, 300, 312)),
    dict(n=7, title="Altı buton (oyun kolu düzeni)",
         need="6 adet 6×6 mm 4 bacaklı buton · 12 erkek-erkek kablo (6 yeşil, 6 kısa siyah) · "
              "multimetre",
         pre=["USB takılı değil.",
              "Butonlar oyun kolu gibi dizilir: solda yön tuşları artı şeklinde (UP üstte, DOWN "
              "altta, LEFT ve RIGHT iki yanda), sağda <b>OK</b> ve <b>BACK</b>.",
              "<b>LEFT, RIGHT, OK, BACK oluğun üstüne</b> oturur: iki bacak üst yarıda (f), iki "
              "bacak alt yarıda (e). Buton bir yönde rahat oturur, öbür yönde oturmaz — zorlama, "
              "90° çevir. Bunlarda kural: <b>sol üst bacağın sütunu GPIO'ya, sağ alt bacağın "
              "sütunu GND'ye</b>. Çapraz bacaklar her zaman anahtarın iki ayrı tarafıdır.",
              "<b>UP ve DOWN oluğa oturmaz</b>, tek bir yarının içine takılır (UP üst yarıya, DOWN "
              "alt yarıya). Burada yön önemlidir: multimetreyi süreklilik (bip) konumuna al, "
              "basmadan bip veren iki bacağı bul; o iki bacak <b>aynı sütuna</b> girmeli. Ters "
              "takılırsa buton hep basılı görünür (bozulmaz, 90° çevirmen yeter)."],
         post=[],
         check="USB'yi tak, konsolu aç. Her basışta <code>menu: sel=&lt;n&gt; \"…\"</code> satırı "
               "ve tık sesi. DOWN/UP seçimi değiştirir, OK girer, BACK çıkar. Menüde <b>Buzzer "
               "Test</b> uygulamasında <code>buzzertest: tone … Hz</code> ve ses.",
         trouble="Basmadan sürekli satır akıyorsa: UP veya DOWN ters takılı (90° çevir) ya da bir "
                 "kablo GND yerine + raya gitmiş. Hiç tepki yoksa o butonun GND kablosu eksik.",
         zoom=(22, 150, 260, 300)),
    dict(n=8, title="Ekran (GMT130, 1,3\" ST7789) — büyük board'un üstüne",
         need="GMT130 ekran · 7 erkek-erkek kablo (2'si kısa)",
         pre=["USB takılı değil.",
              "Ekran (yaklaşık 27,5 × 39 mm) pinleriyle büyük board'a takılır ve board'un üstüne "
              "yatar. Pinlerin girdiği sütunların <b>ekranın altında kalmayan</b> delikleri (g, h, "
              "i, j) kablolar içindir; bu yüzden pinler oluğun hemen arkasındaki sıraya (f) girer "
              "ve gövde öne doğru yatar. Ekranın altında kalan delikler kullanılamaz — o bölge "
              "(alt yarının 54–63. sütunları) bu yüzden boş bırakıldı.",
              "Ekranın pin başlığı arka yüzünden çıkıyorsa takınca yüzü yukarı bakar (istenen). "
              "Pinler ön yüzden çıkıyorsa ekran ters durur; o zaman bana yaz.",
              "Ekrandaki <b>SCL</b> ve <b>SDA</b> I²C değildir; adımlardaki pinlere bağla. Ekranda "
              "CS pini yok — bu normal.",
              "VCC ve GND hemen yanındaki <b>üst raylara</b> (3V3 ve GND) gider. 5V rayı ekranın "
              "altında, öbür kenarda kalır; ekrana 5 V gitme ihtimali yoktur."],
         post=["Ekran kablolarını kısa tut (15 cm'den kısa); ekran 20 MHz ile sürülür."],
         check="USB'yi tak: konsolda <code>display: init 240x240 …</code>, ekranda menü. Menüden "
               "<b>Display Test</b>: yazı düz ve soldan sağa mı, kırmızı kırmızı mı, kenarda boşluk "
               "veya çöp var mı? Not al. <b>Burada ana cihaz hazır</b>: ESP32 + ekran + butonlar.",
         trouble="Ekran karanlık: BLK kablosu (küçük board j18 → i63) ve VCC (j58 → + ray). Arka "
                 "ışık var ama beyaz/gri: SCL/SDA/DC/RES yerlerini kontrol et. Renkler ters, "
                 "görüntü aynalı veya baş aşağı: kablolar doğru; ayar <code>menuconfig → AKN → "
                 "Display</code> altında (INVERT, BGR, MIRROR, SWAP). Ne gördüğünü yaz, birlikte "
                 "ayarlarız.",
         zoom=(330, 180, 410, 320)),
    dict(n=9, title="SD kart modülü (HW-203) — isteğe bağlı",
         need="HW-203 SD modülü · FAT32 biçimli SD kart · 3 erkek-erkek + 6 dişi-erkek kablo",
         pre=["USB takılı değil.",
              "Modülü tanı: üzerinde <b>AMS1117</b> yazan 3 bacaklı küçük regülatör varsa "
              "aşağıdaki gibi <b>5V</b> pinini kullan, 3V3 pinini boş bırak. Regülatör yoksa "
              "VCC'yi 5V yerine <b>üst + raya (3V3)</b> bağla.",
              "Şekildeki pin sırası örnektir. Kendi modülündeki yazıya bak: kabloyu <b>yazısı "
              "aynı olan pine</b> tak, hedef delik değişmez.",
              "Önce ESP32'den büyük board'a üç SPI kablosu: bunlar <b>44, 46, 48. sütunlarda</b> "
              "bir kavşak oluşturur; SD ve RC522 aynı hatları buradan alır."],
         post=["İkinci GND pini (varsa) boş kalabilir. SD kartı modüle tak."],
         check="USB'yi tak: <code>storage: mounted sdspi total=… free=…</code>. Kartsız açılışta "
               "<code>storage: no card</code>. Menüden Storage → Write test: "
               "<code>storageapp: wtest ok bytes=…</code>.",
         trouble="Kart takılıyken <code>no card</code>: VCC doğru raya mı (AMS1117 notu), CS j12'de "
                 "değil a12'de mi (alt kenar), kart FAT32 mi?",
         zoom=(100, 30, 560, 330)),
    dict(n=10, title="NFC — RC522 — isteğe bağlı",
         need="RC522 modülü (pin başlığı lehimli) · 7 dişi-erkek kablo",
         pre=["USB takılı değil.",
              "RC522'nin pin başlığı genelde ayrı gelir: 8 pinlik düz başlığı modüle lehimle "
              "(kısa uçlar modülün içinden geçer, lehim arka yüzde).",
              "<b>RC522 yalnız 3,3 V ile çalışır.</b> 3.3V pini 5V rayına giderse modül bozulur.",
              "Buradaki <b>SDA</b> da I²C değildir: SPI seçme hattıdır. <b>IRQ</b> boş kalır."],
         post=[],
         check="USB'yi tak: konsolda <code>nfc: rc522 version=0x..</code> — 0x91/0x92 (orijinal) "
               "veya 0x88/0x12/0xB2 (klon) iyidir. Sonra kendi NTAG/Ultralight etiketini NFC "
               "uygulamasında okut.",
         trouble="<code>version=0x00</code> veya <code>0xFF</code>: SDA (j8), RST (j7), MISO ve "
                 "3.3V'u kontrol et; SD modülünü geçici çıkarıp dene.",
         zoom=(22, 0, 723, 330)),
    dict(n=11, title="IR alıcı — isteğe bağlı",
         need="38 kHz IR alıcı modülü (3 pinli küçük kart) · 3 erkek-erkek kablo",
         pre=["USB takılı değil.",
              "Çıplak 3 bacaklı alıcın (VS1838B) varsa filtre parçaları gerekir: bağlantısı "
              "<code>wiring.pdf</code> Şekil 12'de."],
         post=[],
         check="USB'yi tak, IR uygulamasını aç, kendi kumandanın bir tuşuna bas: ekranda bir kod "
               "görünür.",
         trouble="Kod gelmiyorsa S/+/− sırasını modülün yazısıyla karşılaştır; + 5V rayına "
                 "gitmemiş olmalı.",
         zoom=(380, 14, 300, 342)),
    dict(n=12, title="IR verici (BC337 sürücü) — isteğe bağlı",
         need="BC337-40 transistör · IR LED · 33 Ω, 1 kΩ, 10 kΩ direnç · 2 erkek-erkek kablo",
         pre=["USB takılı değil.",
              "Bu devrede 5 V yalnız IR LED'e gider; hiçbir GPIO'ya 5 V değmez.",
              "33 Ω direnç en az 0,5 W olmalı. Elinde yalnız 1/4 W varsa 47–68 Ω kullan."],
         post=[],
         check="USB'yi tak, IR uygulamasından bir kod gönder, telefon kamerasıyla (çoğunlukla ön "
               "kamera) IR LED'e bak: gönderirken mor/beyaz yanıp söner. BC337 ve 33 Ω ısınmamalı.",
         trouble="LED hiç yanmıyorsa IR LED ters veya BC337 bacak sırası yanlış (düz yüz sana "
                 "bakarken C-B-E). Bir parça ısınıyorsa hemen USB'yi çek.",
         zoom=(400, 246, 210, 202)),
]

CSS = """
@page { size: A4; margin: 12mm 11mm 13mm 11mm; }
* { box-sizing: border-box; }
html { -webkit-print-color-adjust: exact; print-color-adjust: exact; }
body { font-family: "Helvetica Neue", Helvetica, Arial, sans-serif; font-size: 10.3pt;
       line-height: 1.4; color: #111; margin: 0 auto; max-width: 188mm; }
h1 { font-size: 20pt; margin: 0 0 2mm 0; }
h2 { font-size: 15pt; margin: 0 0 2mm 0; padding: 1.5mm 3mm; background: #263238; color: #fff;
     border-radius: 2mm; break-after: avoid; }
h3 { font-size: 11.5pt; margin: 3mm 0 1.2mm 0; break-after: avoid; }
p, ul, ol { margin: 1.2mm 0 2mm 0; }
li { margin: 0.8mm 0; }
.page { break-before: page; }
.need { background: #eef3f7; border-left: 4px solid #1565c0; padding: 1.5mm 3mm; margin: 2mm 0; }
.check { background: #e8f5e9; border-left: 4px solid #2e7d32; padding: 1.5mm 3mm; margin: 2mm 0;
         break-inside: avoid; }
.trouble { background: #fff8e1; border-left: 4px solid #e0a800; padding: 1.5mm 3mm; margin: 2mm 0;
           break-inside: avoid; }
.warn { border: 2px solid #c62828; background: #fdecea; padding: 2mm 3mm; margin: 2mm 0;
        break-inside: avoid; }
ol.steps { padding-left: 0; list-style: none; counter-reset: s; }
ol.steps li { position: relative; padding-left: 9mm; margin: 1.3mm 0; break-inside: avoid; }
ol.steps li .n { position: absolute; left: 0; top: -0.3mm; width: 6.2mm; height: 6.2mm;
                 border: 1.6px solid #c62828; color: #c62828; border-radius: 50%;
                 text-align: center; font-weight: bold; font-size: 9pt; line-height: 5.6mm; }
ol.steps li.pre .n { border-color: #546e7a; color: #546e7a; }
.sw { display: inline-block; width: 3mm; height: 3mm; border-radius: 0.6mm; vertical-align: -0.3mm;
      border: 0.5px solid #333; }
figure { margin: 1.5mm 0 2mm 0; break-inside: avoid; text-align: center; }
figcaption { font-size: 8.8pt; color: #444; margin-top: 0.5mm; }
svg.fig { width: 100%; height: auto; }
svg.zoom { display: block; margin: 0 auto; width: auto; max-width: 100%; border: 1px solid #bbb; border-radius: 2mm; }
table { border-collapse: collapse; width: 100%; margin: 1.5mm 0 2.5mm 0; font-size: 9pt; }
th, td { border: 1px solid #999; padding: 1mm 1.6mm; vertical-align: top; text-align: left; }
th { background: #e6e6e6; }
tr { break-inside: avoid; }
thead { display: table-header-group; }
code { font-family: Menlo, "Courier New", monospace; font-size: 8.8pt; }
pre { font-family: Menlo, "Courier New", monospace; font-size: 8.6pt; background: #f3f3f3;
      border: 1px solid #ccc; padding: 1.5mm 3mm; white-space: pre-wrap; margin: 1.2mm 0 2mm 0;
      break-inside: avoid; }
.band { display: inline-block; width: 4mm; height: 4mm; border: 0.5px solid #333;
        vertical-align: -0.8mm; margin-right: 0.4mm; }
.meta { font-size: 9.5pt; color: #333; }
.box td.cb { width: 8mm; }
"""

CMDS = """<h3>Derle (bilgisayarda, depo klasöründe)</h3>
<pre>scripts/build.sh --docker --kit
# çıktı: build/kit/</pre>
<h3>Portu bul (macOS)</h3>
<pre>ls /dev/cu.*</pre>
<p>Komutu USB'yi takmadan önce ve taktıktan sonra çalıştır: yeni çıkan ad senin portundur
(<code>/dev/cu.usbserial-…</code>, <code>/dev/cu.wchusbserial-…</code> veya
<code>/dev/cu.usbmodem…</code>). Aşağıda <code>PORT</code> yazan yere onu yaz.</p>
<h3>Yükle</h3>
<pre>python3 -m pip install esptool
cd build/kit
python3 -m esptool --chip esp32s3 -p PORT -b 460800 write_flash @flash_args</pre>
<h3>Konsolu aç (çıkış: Ctrl+])</h3>
<pre>python3 -m serial.tools.miniterm PORT 115200</pre>
<p>Konsol açıkken kartın <b>RST</b> düğmesine basarsan açılış satırlarını baştan görürsün.</p>"""


def esc(s):
    return s  # step texts are trusted HTML fragments written above


def stage_html(st):
    n = st["n"]
    full = svg_doc(scene(n), CANVAS if n >= 8 else CANVAS[:3] + (462,))
    zx, zy, zw, zh = st["zoom"]
    zoom = svg_doc(scene(n), (zx, zy, zw, zh), cls="zoom")
    zoom_h = min(100.0, 186.0 * zh / zw)
    zoom = zoom.replace('class="zoom"', 'class="zoom" style="height:%.1fmm"' % zoom_h, 1)
    o = ['<section class="page"><h2>Aşama %d — %s</h2>' % (n, st["title"])]
    o.append('<div class="need"><b>Gerekenler:</b> %s</div>' % st["need"])
    o.append('<figure>%s<figcaption>Şekil %d.1 — Genel görünüm. Bu aşamada eklenenler canlı '
             'renkte ve kırmızı numaralı; önceki aşamalar soluk.</figcaption></figure>' % (full, n))
    steps = []
    for t in st.get("pre", []):
        steps.append('<li class="pre"><span class="n">•</span>%s</li>' % t)
    for k, e in enumerate(steps_of(n), 1):
        steps.append('<li><span class="n">%d</span>%s</li>' % (k, e["step"]))
    for t in st.get("post", []):
        steps.append('<li class="pre"><span class="n">•</span>%s</li>' % t)
    o.append('<figure>%s<figcaption>Şekil %d.2 — Yakın plan. Numaralar aşağıdaki adımlarla aynı.'
             '</figcaption></figure>' % (zoom, n))
    o.append('<h3>Adımlar</h3><ol class="steps">%s</ol>' % "".join(steps))
    if st.get("cmds"):
        o.append(CMDS)
    o.append('<div class="check"><b>Kontrol:</b> %s</div>' % st["check"])
    o.append('<div class="trouble"><b>Sorun olursa:</b> %s</div>' % st["trouble"])
    o.append("</section>")
    return "".join(o)


def band_cells(value):
    return "".join('<span class="band" style="background:%s"></span>' % BAND[c]
                   for c in RES_BANDS[value])


def master_table():
    rows = []
    for e in ELEMENTS:
        if not e["step"]:
            continue
        rows.append("<tr><td>%d</td><td>%s</td><td>%s</td><td>%s</td><td class='cb'>☐</td></tr>"
                    % (e["stage"], e["frm"], e["to"], e["kind"]))
    return ("<table class='box'><thead><tr><th>Aşama</th><th>Nereden / parça</th><th>Nereye</th>"
            "<th>Tür</th><th>✓</th></tr></thead><tbody>%s</tbody></table>" % "".join(rows))


def build():
    o = ['<!DOCTYPE html><html lang="tr"><head><meta charset="utf-8">'
         '<title>AKN ONE — Aşama aşama breadboard kurulumu</title><style>%s</style></head><body>'
         % CSS]
    o.append('<h1>AKN ONE — Aşama aşama breadboard kurulumu</h1>')
    o.append('<p class="meta">Kart: ESP32-S3 N16R8 (DevKitC-1 pin düzeni) · Firmware: '
             '<code>scripts/build.sh --docker --kit</code> · Bu kılavuz <b>nereye ne takılacağını'
             '</b> anlatır; her bağlantının elektriksel açıklaması <code>wiring.pdf</code>\'tedir. '
             'İkisi aynı pin haritasını kullanır. <b>İkinci yol:</b> ana cihazı (ESP32 + ekran + '
             'butonlar) tek büyük board\'a kuran <code>assembly-b.pdf</code>.<br><b>Geniş kart:</b> '
             'ESP32 kartının iki pin sırası arası 25,4 mm ise (takınca yalnız bir tarafta boş '
             'delik kalıyorsa) bu kılavuz olmaz; <code>assembly-b.pdf</code>\'yi kullan.<br><b>Durum:</b> bu yerleşim henüz gerçek donanımda '
             'denenmedi; ilk kurulumun aynı zamanda ilk doğrulamadır.</p>')
    o.append('<figure>%s<figcaption>Bitmiş kurulum (Aşama 12 sonu). Küçük board arkada: yalnız '
             'ESP32. Büyük board önde: solda oyun kolu düzeninde butonlar, sağda ekran; raylar, '
             'LED, buzzer, IR. SD ve RC522 isteğe bağlıdır, küçük board\'un sağında masada durur.</figcaption>'
             '</figure>' % svg_doc(scene(99, fade=False), CANVAS))
    o.append('<div class="warn"><b>Dört altın kural.</b> (1) Kablo takarken veya çıkarırken USB '
             '<b>takılı olmasın</b>. (2) <b>Hiçbir GPIO\'ya 5 V bağlama</b>; 5 V yalnız SD '
             'modülüne ve IR LED dalına gider. (3) RC522 ve ekran <b>yalnız 3V3</b>. (4) Her aşamadan '
             'sonra test et; çalışmayan aşamayı geçme.</div>')
    o.append('<h3>Aşamalar</h3><ol>%s</ol>' % "".join(
        "<li>%s</li>" % s["title"] for s in STAGES))
    o.append('<p>Ek: tüm bağlantıların tek tablosu (işaretlemek için) en sonda.</p>')

    # Before you start
    o.append('<section class="page"><h2>Başlamadan önce</h2>')
    o.append('<h3>Breadboard nasıl çalışır?</h3>')
    o.append('<figure>%s<figcaption>Delikler içeriden metal şeritlerle gruplanmıştır. Aynı '
             'gruptaki deliklere takılan her şey birbirine bağlı olur.</figcaption></figure>'
             % bb_explainer())
    o.append('<p>Bu kılavuzda bir delik <b>sütun numarası + yarı</b> ile söylenir (ör. '
             '<i>28. sütun, alt yarı</i>). Parantez içindeki harf+sayı (<code>c28</code>) tam '
             'deliği verir. Bazı board\'larda harfler ters sırada yazılıdır (a üstte): önemli olan '
             '<b>sütun numarası ve hangi yarı</b> olduğudur; aynı sütunun aynı yarısındaki 5 delik '
             'zaten birbirine bağlıdır.</p>')
    o.append('<h3>Hangi board\'a ne takılacak</h3><table><thead><tr><th>Yer</th><th>Ne</th>'
             '</tr></thead><tbody>'
             '<tr><td><b>Küçük board (400)</b>, arkada</td><td>Yalnız ESP32 kartı.</td></tr>'
             '<tr><td><b>Büyük board (830)</b>, önde</td><td>Güç rayları (üst: 3V3 + GND, alt: '
             '5V + GND), solda oyun kolu düzeninde 6 buton, <b>sağda ekran</b> (pinleri f57…f63), durum '
             'LED\'i, buzzer, IR alıcı modülü, IR verici devresi, SPI kavşağı (44-46-48. sütunlar).'
             '</td></tr>'
             '<tr><td><b>Masada</b>, küçük board\'un sağında (isteğe bağlı)</td><td>SD modülü ve '
             'RC522: board\'a takılmaz, dişi-erkek kabloyla bağlanır. Ana cihaz (ESP32 + ekran + '
             'butonlar) bunlar olmadan çalışır; Aşama 8\'den sonra durabilirsin.</td></tr>'
             '<tr><td>Kullanılmıyor</td><td>Super Mini\'ler, WROOM-32U, HW-131 ve LM2596 güç '
             'modülleri, Flying Fish sensörleri. Her şey ESP32\'nin USB\'sinden beslenir; ikinci bir '
             'güç kaynağı bağlama.</td></tr></tbody></table>')
    n_mm = sum(1 for e in ELEMENTS if e["kind"] == "E-E")
    n_mm_core = sum(1 for e in ELEMENTS if e["kind"] == "E-E" and e["stage"] <= 8)
    n_fm = sum(1 for e in ELEMENTS if e["kind"] == "D-E")
    o.append('<h3>Kablolar</h3><ul><li><b>Erkek-erkek</b> (iki ucu iğne): board\'dan board\'a. '
             'Toplam %d adet; ana cihaz için (Aşama 1–8) %d adet.</li><li><b>Dişi-erkek</b> (bir '
             'ucu yuva): yalnız SD ve RC522 için, %d adet. Dişi ucu modülün pinine geçer.</li>'
             % (n_mm, n_mm_core, n_fm)
             +
             '<li>Renkler öneridir; ama şunu mutlaka uygula: <b>kırmızı = 3V3, turuncu = 5V, '
             'siyah = GND</b>. Sonradan hata ararken çok işe yarar.</li></ul>')
    o.append('<h3>Dirençleri tanı</h3><p>Renk halkalarını okumak zorsa multimetreyi Ω konumuna '
             'al ve ölç (bacaklara elinle dokunma). 4 halkalı dirençlerde renkler:</p>'
             '<table><thead><tr><th>Değer</th><th>Halkalar</th><th>Yazıyla</th><th>Nerede</th>'
             '</tr></thead><tbody>')
    for v, where, words in (("33 Ω", "IR verici (Aşama 12)", "turuncu, turuncu, siyah, altın"),
                            ("100 Ω", "Buzzer (Aşama 6)", "kahverengi, siyah, kahverengi, altın"),
                            ("330 Ω", "Durum LED'i (Aşama 5)", "turuncu, turuncu, kahverengi, altın"),
                            ("1 kΩ", "IR verici (Aşama 12)", "kahverengi, siyah, kırmızı, altın"),
                            ("10 kΩ", "IR verici (Aşama 12)", "kahverengi, siyah, turuncu, altın")):
        o.append("<tr><td><b>%s</b></td><td>%s</td><td>%s</td><td>%s</td></tr>"
                 % (v, band_cells(v), words, where))
    o.append('</tbody></table><p class="meta">5 halkalı (mavi gövdeli) dirençlerde dördüncü halka '
             'çarpandır; emin değilsen ölç.</p>')
    o.append('<h3>LED ve parça yönleri</h3><ul><li><b>LED</b>: uzun bacak +, kısa bacak −; '
             'gövdenin düz kenarı − tarafı.</li><li><b>Buzzer</b>: üstte + işareti veya uzun '
             'bacak +.</li><li><b>BC337</b>: yazılı düz yüz sana bakarken soldan C, B, E.</li>'
             '<li>Dirençlerin yönü yoktur.</li></ul>')
    o.append('<h3>Lehim gereken yerler</h3><p>ESP32 kartının iki pin sırası lehimli olmalı '
             '(genelde öyle gelir). RC522\'nin 8 pinlik başlığı çoğu zaman ayrı gelir: Aşama '
             '10\'dan önce lehimle. Ekran ve SD modülü lehimli gelir.</p></section>')

    for st in STAGES:
        o.append(stage_html(st))

    o.append('<section class="page"><h2>Son kontrol</h2><ul>'
             '<li>Kartı 10 dakika açık bırak: reset yok, brownout yok, hiçbir parça ısınmıyor.</li>'
             '<li>Kurulumun yukarıdan bir fotoğrafını çek.</li>'
             '<li><code>wiring.pdf</code>\'in son sayfasındaki kontrol listesini doldur ve konsol '
             'çıktısıyla birlikte sakla: pin haritası, ekran ayarları ve RC522 sürücüsü bu '
             'sonuçlarla doğrulanacak.</li></ul>')
    o.append('<h3>Tüm bağlantılar</h3>%s</section>' % master_table())
    o.append("</body></html>\n")
    return "".join(o)


def main():
    check_pins()
    # The guide's header positions for the GPIOs must agree with the J1/J3 tables above.
    assert header_of(10) == ("J1", 16) and header_of(47) == ("J3", 17)
    out = Path(sys.argv[2]) if len(sys.argv) == 3 and sys.argv[1] == "--out" else OUT
    out.write_text(build(), encoding="utf-8")
    print("wrote %s (%d steps)" % (out, sum(1 for e in ELEMENTS if e["step"])))


if __name__ == "__main__":
    main()
