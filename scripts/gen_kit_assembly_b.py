#!/usr/bin/env python3
"""Generates docs/archive/legacy-bringup/kit/assembly-b.html, the second assembly route (AKN-1608).

Route B puts everything on the 830-point board: ESP32, display and six buttons, then the
optional status LED, buzzer, SPI junction and IR LED in columns 31-38; SD, RC522 and the IR
receiver module sit on the table. The route is drawn for the owner's wide ESP32 board (headers
1.0 inch apart, AKN-1610) as the owner built it (AKN-1611): the display's pins are in i19-i25,
and the front header, which has no free hole, is reached by four flat solid wires laid under the
board before it goes in (ADR-0047). The pin map is the same as route A (assembly.html) and as
wiring.pdf, so the same firmware runs on both.

The drawing primitives, the pin contract and its check against the board source come from
gen_kit_assembly.py; this file holds only route B's placement, wires and texts. As there, every
figure and every numbered step comes from one element list.

Usage:  scripts/gen_kit_assembly_b.py            (writes the HTML)
        scripts/gen_kit_assembly_b.py --out FILE (writes it elsewhere; scripts/check.sh compares)
"""
import html
import re
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import gen_kit_assembly as g  # noqa: E402

OUT = g.REPO / "docs" / "archive" / "legacy-bringup" / "kit" / "assembly-b.html"
GPIO, KEYS, J1, J3 = g.GPIO, g.KEYS, g.J1, g.J3
RED, BLK, ORG, YEL, PUR, GRN = g.RED, g.BLK, g.ORG, "#e6a700", "#7b1fa2", "#2e7d32"
TEAL, PINK, BRN = "#00897b", "#c2185b", "#6d4c41"

# ---------------------------------------------------------------------------------------------
# Geometry. The big board is in front; the small board stands behind its right half, the two
# right edges in line, so small-board column s sits behind big-board column s + 33.
# ---------------------------------------------------------------------------------------------
BB = g.Board(30, 254, 63, "BÜYÜK BOARD (830) — ana cihaz", swap_top=True)
BB.title_above = False
CANVAS = (0, 0, 720, 500)
CORE_VIEW = (0, 222, 720, 268)
CORE_LAST = 7

# The ESP32 lies across the big board's channel turned round: USB ports on the LEFT, antenna on
# the RIGHT. Pin 1 of each header is at the antenna end, so pin N is in column 64 - N; J1 is in
# row i (free hole j, at the back) and J3 in row a (no free hole: the board is 1.0 inch wide; the
# four J3 signals in use come out under the board, see LANES).
def esp_col(pin):
    return 64 - pin


def esp_hole(gpio=None, header=None, pin=None):
    if header is None:
        header, pin = g.header_of(gpio)
    if header != "J1":
        raise ValueError("J3 has no free hole in route B (use LANES): %s-%d" % (header, pin))
    return BB.pt(esp_col(pin), "j")


def espname(gpio=None, header=None, pin=None, label=None):
    """Names an ESP32 pin by the label printed next to it, never by the header's name."""
    if header is None:
        header, pin = g.header_of(gpio)
    esp_hole(header=header, pin=pin)
    col = esp_col(pin)
    return ("ESP32'nin <b>%s</b> pini (kartta yanında <b>%s</b> yazar) — büyük board, <b>%d. "
            "sütun</b>, arka kenar, dış delik (j%d)" % (label or ("GPIO%d" % gpio), J1[pin - 1],
                                                        col, col))


def bbname(col, row):
    if row in ("T+", "T-", "B-"):
        rail = {"T+": "üst <b>kırmızı (+) ray = 3V3</b>", "T-": "üst <b>mavi (−) ray = GND</b>",
                "B-": "alt <b>mavi (−) ray = GND</b>"}[row]
        return "büyük board, %s, %d. sütun hizası" % (rail, col)
    half = "üst yarı" if row in g.UPPER else "alt yarı"
    return "büyük board, <b>%d. sütun, %s</b> (%s%d)" % (col, half, row, col)


def esp32():
    x0, x1 = BB.cx(42) - 26, BB.cx(63) + 15
    yt, yb = BB.pt(1, "j")[1] + 4, BB.pt(1, "a")[1] + 7
    s = ('<rect x="%.1f" y="%.1f" width="%.1f" height="%.1f" rx="3" fill="#1f2a3a" '
         'stroke="#000"/>' % (x0, yt, x1 - x0, yb - yt))
    s += ('<rect x="%.1f" y="%.1f" width="88" height="%.1f" fill="#b0b7bf" stroke="#666"/>'
          % (x1 - 90, yt + 18, yb - yt - 36))
    s += ('<rect x="%.1f" y="%.1f" width="14" height="%.1f" fill="#c9a227" opacity="0.5"/>'
          % (x1 - 16, yt + 18, yb - yt - 36))
    s += ('<text x="%.1f" y="%.1f" font-size="8" font-weight="bold" text-anchor="middle">'
          'ESP32-S3</text><text x="%.1f" y="%.1f" font-size="7" text-anchor="middle">N16R8'
          '</text>' % (x1 - 52, (yt + yb) / 2 - 2, x1 - 52, (yt + yb) / 2 + 8))
    s += ('<text x="%.1f" y="%.1f" font-size="6" text-anchor="middle" transform="rotate(90 '
          '%.1f %.1f)">anten</text>' % (x1 - 9, (yt + yb) / 2, x1 - 9, (yt + yb) / 2))
    for ly in (yt + 24, yb - 32):
        s += ('<rect x="%.1f" y="%.1f" width="14" height="10" rx="2" fill="#9e9e9e" '
              'stroke="#444"/>' % (x0 - 2, ly - 2))
    s += ('<text x="%.1f" y="%.1f" font-size="6" fill="#fff" text-anchor="middle">2× USB-C</text>'
          % (x0 + 30, (yt + yb) / 2 + 3))
    for i in range(22):
        c = esp_col(i + 1)
        for hdr, row, dy in ((J1, "i", 7), (J3, "a", -5.5)):
            px, py = BB.pt(c, row)
            ty = py + dy
            s += ('<rect x="%.1f" y="%.1f" width="5" height="5" fill="#e0b84a" stroke="#7a5d10" '
                  'stroke-width="0.5"/>' % (px - 2.5, py - 2.5))
            name = hdr[i]
            col = "#ff8a80" if name in ("3V3", "5V") else ("#bdbdbd" if name == "G" else "#fff")
            s += ('<text x="%.1f" y="%.1f" font-size="5.2" fill="%s" text-anchor="middle">%s'
                  '</text>' % (px, ty, col, name))
    s += ('<text x="%.1f" y="%.1f" font-size="6" fill="#fff">arka sıra</text>'
          % (x0 + 30, BB.pt(1, "i")[1] + 17))
    s += ('<text x="%.1f" y="%.1f" font-size="6" fill="#fff">ön sıra</text>'
          % (x0 + 30, BB.pt(1, "a")[1] - 15))
    return s, (x1 - 52, yt + 30)


def free_holes():
    s = ""
    for c in range(42, 64):
        for r in ("j",):
            s += ('<circle cx="%.1f" cy="%.1f" r="4" fill="none" stroke="#f9a825" '
                  'stroke-width="1.6"/>' % BB.pt(c, r))
    return s, (BB.cx(52), BB.pt(1, "j")[1] - 10)


def usb_cable():
    x = BB.cx(42) - 28
    y = BB.pt(1, "h")[1] + 6
    s = ('<path d="M%.1f,%.1f L%.1f,%.1f Q%.1f,%.1f %.1f,%.1f L%.1f,%.1f" fill="none" '
         'stroke="#555" stroke-width="6" stroke-linecap="round"/>'
         % (x, y, x - 14, y, x - 28, y, x - 28, y - 16, x - 28, BB.y - 30))
    s += ('<text x="%.1f" y="%.1f" font-size="7" font-weight="bold" text-anchor="end">USB → '
          'bilgisayar</text>' % (x - 34, BB.y - 22))
    return s, (x - 20, y + 12)


# Wire routes ----------------------------------------------------------------------------------
def arc(p1, p2, color, t=0.3):
    """Two holes on the big board's back half: the wire arcs back over the top rails."""
    up = 10 + 0.22 * abs(p2[0] - p1[0])
    ctl = ((p1[0] + p2[0]) / 2, min(p1[1], p2[1]) - up)
    svg, _ = g.quad(p1, p2, ctl, color)
    # NOTE: the badge sits at the end where the arcs are spread apart (t from the ESP32 end); at
    # the midpoint, arcs between neighbouring columns would stack their badges.
    pt = tuple((1 - t) ** 2 * p1[k] + 2 * t * (1 - t) * ctl[k] + t * t * p2[k] for k in (0, 1))
    return svg, pt


def mod_to(pin, p2, color):
    return g.bez(p2, pin, (p2[0], p2[1] + (40 if p2[1] < 230 else -40)), (pin[0], pin[1] + 30),
                 color, fem2=True)


# ---------------------------------------------------------------------------------------------
# The build
# ---------------------------------------------------------------------------------------------
ELEMENTS = []


def add(stage, draw, step=None, layer=1, frm=None, to=None, kind=None):
    ELEMENTS.append({"stage": stage, "draw": draw, "step": step, "layer": layer,
                     "frm": frm, "to": to, "kind": kind})


def wire(stage, draw, frm, to, color, kind="E-E", extra=""):
    text = g.wire_step(frm, to, color, "erkek-erkek" if kind == "E-E"
                       else "dişi-erkek (dişi ucu modüle)") + extra
    add(stage, draw, text, layer=3, frm=frm, to=to, kind=kind)


def short(stage, p1, p2, color, frm, to, text, bulge=(6, 0)):
    add(stage, lambda: g.jumper(p1, p2, color, bulge), text, frm=frm, to=to, kind="E-E")


# Stage 1 — big board rails ---------------------------------------------------------------------
# NOTE: no wiring here: the kit board's rails run end to end, so no bridges are needed.

# Stage 2 — solid wires under the ESP32 --------------------------------------------------------
# NOTE: the owner's ESP32 stands on its header spacers, so a flat solid wire fits between the
# board and the breadboard (AKN-1611, ADR-0047). Each front-header signal gets its own row
# (b, c, d, e) under the board and comes out left of it, in a column of its own (35-38). The wires
# must go in before the ESP32: the holes are under it.
LANES = [  # (gpio, label, row under the ESP32, column it comes out in, colour)
    (GPIO["nfc_spi_rst"], "NFC RST", "e", 38, "#ad1457"),
    (GPIO["nfc_spi_cs"], "NFC SDA/CS", "d", 37, "#00838f"),
    (GPIO["ir_rx"], "IR alıcı", "c", 36, "#9e9d24"),
    (GPIO["ir_tx"], "IR verici", "b", 35, PUR),
]
NODE = {gpio: col for gpio, _, _, col, _ in LANES}


def lane_draw(p1, p2, color):
    def f():
        svg, _ = g.ortho([p1, p2], color)
        return svg, (p2[0] + 9, p2[1])
    return f


for gpio, label, row, col, color in LANES:
    hdr, pin = g.header_of(gpio)
    src = esp_col(pin)
    p1, p2 = BB.pt(src, row), BB.pt(col, row)
    cm = ((src - col) * 2.54 + 14) / 10
    add(2, lane_draw(p1, p2, color),
        "<span class='sw' style='background:%s'></span> Tek telli kablo, <b>≈ %.1f cm</b> (iki "
        "ucundan 6–7 mm soyulmuş): bir ucu <b>%s%d</b>. Bu delik, ESP32 takılınca ön sıradaki "
        "<b>%s</b> yazan pinle aynı sütundadır (%s). Teli deliğin hemen üstünden 90° bük, "
        "board'a yapıştır gibi yatır, <b>%s sırası boyunca sola</b> uzat, öbür ucunu <b>%s%d</b>'ye "
        "tak. Bu sütun (%d) artık <b>GPIO%d</b> demektir."
        % (color, cm, row, src, J3[pin - 1], label, row, row, col, col, gpio),
        layer=1, frm="tek telli: %s%d (ESP32 %s)" % (row, src, J3[pin - 1]),
        to="%s%d (%s)" % (row, col, label), kind="tek telli")

# Stage 3 — ESP32 ------------------------------------------------------------------------------
add(3, esp32, None, layer=2)
add(3, free_holes, None, layer=4)

# Stage 4 — USB --------------------------------------------------------------------------------
add(4, usb_cable, None, layer=4)

# Stage 5 — power: two short jumpers at the ESP32, one long GND link between the rails ----------
GND_LINK = 28
short(5, esp_hole(header="J1", pin=1), BB.pt(esp_col(1), "T+"), RED,
      "j63 (ESP32 3V3)", "üst + ray (3V3)",
      "Kısa kırmızı kablo: <b>j63</b> (ESP32'nin anten ucundaki ilk pini, yanında <b>3V3</b> "
      "yazar) → hemen üstündeki "
      "<b>kırmızı (+) ray</b>. Bu ray artık 3V3'tür.", bulge=(-7, 0))
short(5, esp_hole(header="J1", pin=22), BB.pt(esp_col(22), "T-"), BLK,
      "j42 (ESP32 G)", "üst − ray (GND)",
      "Kısa siyah kablo: <b>j42</b> (arka sıranın USB ucundaki son pini, yanında <b>G</b> "
      "yazar) → üstteki "
      "<b>mavi (−) ray</b> (kenardaki dış ray; kırmızı rayın üstünden atlar).", bulge=(7, 0))
short(5, BB.pt(GND_LINK, "T-"), BB.pt(GND_LINK, "B-"), BLK,
      "üst − ray, %d. sütun" % GND_LINK, "alt − ray, %d. sütun" % GND_LINK,
      "Uzun siyah kablo: üstteki <b>mavi (−) ray</b>, %d. sütun hizası → alttaki <b>mavi (−) "
      "ray</b>, %d. sütun hizası (ekranın hemen sağından geçer). Alt − ray artık GND'dir."
      % (GND_LINK, GND_LINK), bulge=(14, 0))

# Stage 6 — buttons ----------------------------------------------------------------------------
# NOTE: OK and BACK sit in the board's left corners, legs two rows apart (i/g and d/b) as the
# owner fits them, so row j and row a stay open for their wires and LEFT's (AKN-1612). A
# button's body covers the holes between its legs; check_covered() keeps wires out of them.
# Columns 11-17 stay free.
g.BUTTON_ROWS.setdefault("corner_up", ("i", "g"))
g.BUTTON_ROWS.setdefault("corner_low", ("d", "b"))
BUTTON_AT = {"UP": (5, "upper"), "DOWN": (5, "lower"), "LEFT": (2, "straddle"),
             "RIGHT": (8, "straddle"), "OK": (1, "corner_up"), "BACK": (1, "corner_low")}
# where the GPIO wire lands, and the hole whose GND jumper goes to which rail
BUTTON_WIRING = {"straddle": ("j", "a", "B-"), "upper": ("j", "j", "T-"),
                 "lower": ("a", "a", "B-"), "corner_up": ("j", "j", "T-"),
                 "corner_low": ("a", "a", "B-")}
# the two lower-half wires come round the board's left end on separate tracks
LEFT_TRACK = {"DOWN": (6, 11), "BACK": (10, 15)}
for name, gpio in KEYS:
    c, place = BUTTON_AT[name]
    rt, rb = g.BUTTON_ROWS[place]
    legs = "%s%d, %s%d, %s%d, %s%d" % (rt, c, rt, c + 2, rb, c, rb, c + 2)
    if place == "straddle":
        text = ("<b>%s</b> butonu oluğun üstüne: bacakları <b>%s</b> (ikisi üst, ikisi alt yarıda)."
                % (name, legs))
    else:
        half = "üst" if rt in g.UPPER else "alt"
        where = {"corner_up": " (board'un sol üst köşesi)",
                 "corner_low": " (board'un sol alt köşesi)"}.get(place, "")
        text = ("<b>%s</b> butonu <b>%s yarıya</b>%s, oluğa değil: bacakları <b>%s</b>. Takmadan "
                "önce multimetreyle bak: <b>basmadan bip veren iki bacak aynı sütuna</b> (biri %s, "
                "biri %s sırası) gelmeli; gelmiyorsa butonu 90° çevir."
                % (name, half, where, legs, rt, rb))
    add(6, (lambda c=c, name=name, place=place: g.button(c, name, place, BB)), text,
        frm="%s butonu" % name, to=legs, kind="buton", layer=2)
    p1 = esp_hole(gpio)
    frm = espname(gpio, label="GPIO%d (%s)" % (gpio, name))
    sig_row, gnd_row, rail = BUTTON_WIRING[place]
    p2 = BB.pt(c, sig_row)
    if sig_row in g.LOWER:
        # NOTE: a wire straight to the lower half would lie over the D-pad; this one goes round
        # the board's left end and comes in along the front edge, below row a.
        dy, dx = LEFT_TRACK[name]
        yl, xl = p2[1] + dy, BB.cx(1) - dx
        pts = [p1, (p1[0], BB.y - 8 - (dy - 6)), (xl, BB.y - 8 - (dy - 6)), (xl, yl), (p2[0], yl),
               p2]
        wire(6, (lambda pts=pts: g.ortho(pts, GRN)), frm, bbname(c, sig_row), GRN,
             extra=" Kabloyu butonların üstünden değil, board'un sol ucundan dolaştır.")
    else:
        wire(6, (lambda p1=p1, p2=p2: arc(p1, p2, GRN, t=0.8)), frm, bbname(c, sig_row), GRN)
    rail_txt = "üstteki" if rail == "T-" else "alttaki"
    short(6, BB.pt(c + 2, gnd_row), BB.pt(c + 2, rail), BLK,
          "%s%d" % (gnd_row, c + 2), "%s − ray (GND)" % rail_txt.replace("teki", ""),
          "Kısa siyah kablo: <b>%s%d</b> → %s <b>mavi (−) ray</b> (%s butonunun GND'si)."
          % (gnd_row, c + 2, rail_txt, name))

# Stage 7 — display ----------------------------------------------------------------------------
# NOTE: drawn where the owner put it (photo, AKN-1611): pins in row i, 19-25, the module lying
# forward over the board. Only row j stays free behind each pin.
DCOL = {name: 19 + i for i, name in enumerate(g.DISPLAY_PINS)}
add(7, lambda: g.display_on_board([DCOL[n] for n in g.DISPLAY_PINS], "i", BB),
    "Ekranı tak: pinleri <b>i19 … i25</b> (arka kenardan bir önceki sıra; soldan GND, VCC, SCL, "
    "SDA, RES, DC, BLK). Ekranın yüzü yukarı bakar, gövdesi öne doğru board'un üstüne yatar ve "
    "ön kenardan taşar. Her pinin arkasında tek boş delik kalır: <b>j19 … j25</b>.",
    frm="GMT130 ekran", to="i19 … i25", kind="modül", layer=2)
short(7, BB.pt(DCOL["GND"], "j"), BB.pt(DCOL["GND"], "T-"), BLK, "j19", "üst − ray (GND)",
      "Kısa siyah kablo: <b>j19</b> (ekran GND) → üstteki <b>mavi (−) ray = GND</b> (kenardaki dış "
      "ray; kırmızı rayın üstünden atlar).", bulge=(-6, 0))
short(7, BB.pt(DCOL["VCC"], "j"), BB.pt(DCOL["VCC"], "T+"), RED, "j20", "üst + ray (3V3)",
      "Kısa kırmızı kablo: <b>j20</b> (ekran VCC) → hemen üstündeki <b>kırmızı (+) ray = "
      "3V3</b>.")
for key, pin, color in (("tft_sclk", "SCL", "#1565c0"), ("tft_mosi", "SDA", "#0288d1"),
                        ("tft_rst", "RES", "#455a64"), ("tft_dc", "DC", "#6d4c41")):
    p1, p2 = esp_hole(GPIO[key]), BB.pt(DCOL[pin], "j")
    wire(7, (lambda p1=p1, p2=p2, color=color: arc(p1, p2, color)),
         espname(GPIO[key], label="GPIO%d (ekran %s)" % (GPIO[key], pin)), bbname(DCOL[pin], "j"),
         color)
# NOTE: GPIO21 (tft_bl) is on the front header; the four lanes under the ESP32 are used by NFC
# and IR, so BLK stays on 3V3 (ADR-0046) and the firmware's drive of GPIO21 reaches nothing.
short(7, BB.pt(DCOL["BLK"], "j"), BB.pt(DCOL["BLK"], "T+"), RED, "j25 (ekran BLK)",
      "üst + ray (3V3)",
      "Kısa kırmızı kablo: <b>j25</b> (ekran BLK, arka ışık) → hemen üstündeki <b>kırmızı (+) "
      "ray = 3V3</b>. Arka ışık hep açık kalır.", bulge=(6, 0))

# Stage 8 — status LED -------------------------------------------------------------------------
LED_COL = 34
wire(8, lambda: arc(esp_hole(GPIO["led_status"]), BB.pt(LED_COL, "j"), YEL),
     espname(GPIO["led_status"]), bbname(LED_COL, "j"), YEL)
add(8, lambda: g.led(BB.pt(LED_COL, "h"), BB.pt(LED_COL + 1, "h"), "#ffeb3b", "LED", up=False),
    "LED: <b>uzun bacak (+) h%d</b>, <b>kısa bacak (−) h%d</b>. Düz kenar kısa bacak tarafıdır."
    % (LED_COL, LED_COL + 1), frm="LED", to="anot h%d, katot h%d" % (LED_COL, LED_COL + 1),
    kind="LED")
add(8, lambda: g.resistor(BB.pt(LED_COL + 1, "j"), BB.pt(LED_COL + 1, "T-"), "330 Ω", label_dy=4),
    "<b>330 Ω</b> direnç (turuncu-turuncu-kahverengi): bir bacağı <b>j%d</b>, öbürü üstteki "
    "<b>mavi (−) ray</b> (kırmızı rayın üstünden atlar). Direncin yönü yoktur." % (LED_COL + 1),
    frm="330 Ω", to="j%d ↔ üst − ray" % (LED_COL + 1), kind="direnç")

# Stage 9 — active buzzer, straight on the pin --------------------------------------------------
BUZ_COL = 31
wire(9, lambda: arc(esp_hole(GPIO["buzzer"]), BB.pt(BUZ_COL, "j"), PUR),
     espname(GPIO["buzzer"]), bbname(BUZ_COL, "j"), PUR)
add(9, lambda: g.buzzer(BUZ_COL, BB),
    "Aktif buzzer oluğun üstüne: <b>+ bacağı (uzun, + işaretli) f%d</b>, <b>öbür bacağı e%d</b>. "
    "Direnç yok." % (BUZ_COL, BUZ_COL), frm="aktif buzzer",
    to="+ f%d, − e%d" % (BUZ_COL, BUZ_COL), kind="buzzer", layer=2)
short(9, BB.pt(BUZ_COL, "a"), BB.pt(BUZ_COL, "B-"), BLK, "a%d" % BUZ_COL, "alt − ray (GND)",
      "Kısa siyah kablo: <b>a%d</b> → hemen altındaki <b>mavi (−) ray</b>. 31. sütunun alt yarısı "
      "artık GND'dir (IR verici de kullanır)." % BUZ_COL)

# Stage 10 — SD and the SPI junction ----------------------------------------------------------
JCOL = {"MISO": 36, "SCK": 37, "MOSI": 38}
for key, nm, color in (("miso", "MISO", BRN), ("sclk", "SCK", TEAL), ("mosi", "MOSI", PINK)):
    wire(10, (lambda key=key, nm=nm, color=color: arc(esp_hole(GPIO[key]), BB.pt(JCOL[nm], "j"),
                                                        color, t=0.5)),
         espname(GPIO[key], label="GPIO%d (%s)" % (GPIO[key], nm)), bbname(JCOL[nm], "j"), color)
SDMOD = g.Module(470, 100, "HW-203 SD modülü",
                 ["GND", "3V3", "5V", "CS", "MOSI", "SCK", "MISO", "GND2"], "#0d47a1")
RC522 = g.Module(300, 110, "RC522", ["SDA", "SCK", "MOSI", "MISO", "IRQ", "GND", "RST", "3.3V"],
                 "#1b5e20")
IRRX = g.Module(170, 60, "IR alıcı", ["S", "+", "−"], "#1a237e")


def module_svg(mod):
    return lambda: (mod.svg(), (mod.x + mod.w / 2, 84))


def mod_wire(stage, mod, pin, color, dest, dest_name):
    pp = mod.pin(pin)
    mname = "%s <b>%s</b> pini" % (mod.title, html.escape(pin))
    wire(stage, lambda: mod_to(pp, dest, color), mname, dest_name, color, kind="D-E")


add(10, module_svg(SDMOD), None, layer=2)
mod_wire(10, SDMOD, "GND", BLK, BB.pt(41, "T-"), bbname(41, "T-"))
mod_wire(10, SDMOD, "5V", ORG, esp_hole(header="J1", pin=21), espname(header="J1", pin=21,
                                                                       label="5V"))
mod_wire(10, SDMOD, "CS", "#3949ab", esp_hole(GPIO["sd_cs"]), espname(GPIO["sd_cs"]))
for nm, color in (("MOSI", PINK), ("SCK", TEAL), ("MISO", BRN)):
    mod_wire(10, SDMOD, nm, color, BB.pt(JCOL[nm], "h"), bbname(JCOL[nm], "h"))

# Stage 11 — RC522 -----------------------------------------------------------------------------
add(11, module_svg(RC522), None, layer=2)
mod_wire(11, RC522, "SDA", "#00838f", BB.pt(NODE[GPIO["nfc_spi_cs"]], "a"),
         bbname(NODE[GPIO["nfc_spi_cs"]], "a") + " (Aşama 2'deki GPIO40 teli)")
for nm, color in (("SCK", TEAL), ("MOSI", PINK), ("MISO", BRN)):
    mod_wire(11, RC522, nm, color, BB.pt(JCOL[nm], "g"), bbname(JCOL[nm], "g"))
mod_wire(11, RC522, "GND", BLK, BB.pt(33, "T-"), bbname(33, "T-"))
mod_wire(11, RC522, "RST", "#ad1457", BB.pt(NODE[GPIO["nfc_spi_rst"]], "a"),
         bbname(NODE[GPIO["nfc_spi_rst"]], "a") + " (Aşama 2'deki GPIO41 teli)")
mod_wire(11, RC522, "3.3V", RED, BB.pt(32, "T+"), bbname(32, "T+"))

# Stage 12 — IR receiver module ----------------------------------------------------------------
add(12, module_svg(IRRX), None, layer=2)
mod_wire(12, IRRX, "S", "#9e9d24", BB.pt(NODE[GPIO["ir_rx"]], "a"),
         bbname(NODE[GPIO["ir_rx"]], "a") + " (Aşama 2'deki GPIO48 teli)")
mod_wire(12, IRRX, "+", RED, BB.pt(27, "T+"), bbname(27, "T+"))
mod_wire(12, IRRX, "−", BLK, BB.pt(29, "T-"), bbname(29, "T-"))

# Stage 13 — IR transmitter, straight on the pin ------------------------------------------------
_tx = NODE[GPIO["ir_tx"]]
add(13, lambda: g.resistor(BB.pt(_tx, "d"), BB.pt(32, "d"), "100 Ω", label_dy=-6),
    "<b>100 Ω</b> direnç (kahverengi-siyah-kahverengi): <b>d%d ↔ d32</b>. %d. sütun Aşama 2'deki "
    "GPIO47 telidir." % (_tx, _tx), frm="100 Ω", to="d%d ↔ d32" % _tx, kind="direnç")
add(13, lambda: g.led(BB.pt(32, "c"), BB.pt(31, "c"), "#b3e5fc", "IR LED", up=False),
    "<b>IR LED</b> (şeffaf/mavimsi): <b>uzun bacak (+) c32</b>, <b>kısa bacak (−) c31</b> (31. "
    "sütun GND'dir: Aşama 9'daki a31 kablosu). LED'in başını öne, board'un ön kenarına doğru bük.",
    frm="IR LED", to="anot c32, katot c31", kind="LED")


# ---------------------------------------------------------------------------------------------
# Rendering
# ---------------------------------------------------------------------------------------------
def scene(stage, fade=True):
    layers = {k: [] for k in range(5)}
    badges = []
    n = 0
    for e in ELEMENTS:
        if e["stage"] > stage:
            continue
        svg, bxy = e["draw"]()
        if e["stage"] != stage and fade:
            svg = '<g opacity="0.28">%s</g>' % svg
        layers[e["layer"]].append(svg)
        if e["stage"] == stage and fade and e["step"]:
            n += 1
            badges.append('<g><circle cx="%.1f" cy="%.1f" r="6.2" fill="#fff" stroke="#c62828" '
                          'stroke-width="1.6"/><text x="%.1f" y="%.1f" font-size="7.5" '
                          'font-weight="bold" text-anchor="middle" fill="#c62828" '
                          'dominant-baseline="central">%d</text></g>'
                          % (bxy[0], bxy[1], bxy[0], bxy[1], n))
    body = BB.svg()
    for k in range(5):
        body += "".join(layers[k])
    return body + "".join(badges)


def steps_of(stage):
    return [e for e in ELEMENTS if e["stage"] == stage and e["step"]]


STAGES = [
    dict(n=1, title="Büyük board'u yerleştir ve rayları hazırla",
         need="Büyük (830) breadboard · kâğıt bant ve kalem · "
              "multimetre",
         pre=["Büyük board'u önüne, uzun kenarı sana paralel koy; sütun numaraları (1, 5, 10 … 60) "
              "<b>soldan sağa</b> okunsun. Her şey bu tek board'a takılır; küçük board "
              "kullanılmaz.",
              g.RAIL_ORDER + " Bu aşamada hiç kablo takılmaz.",
              "Rayları bantla etiketle: <b>üst kırmızı (+) = 3V3</b>, <b>üst mavi (−) = GND</b>, "
              "<b>alt mavi (−) = GND</b>, <b>alt kırmızı (+) = KULLANMA</b>. Büyük board'da 5V "
              "rayı yoktur; 5V yalnız ESP32'nin 5V pininden doğrudan SD modülüne gider."],
         post=[],
         check="USB hiçbir yere bağlı değil. Multimetre <b>süreklilik (bip)</b>: üst − ray 1. "
               "sütun ↔ 60. sütun <b>bip</b>; üst + ray 1. ↔ 60. sütun <b>bip</b>; alt − ray 1. ↔ "
               "60. sütun <b>bip</b>; + ray ↔ − ray <b>bip YOK</b>.",
         trouble=g.RAIL_TROUBLE,
         zoom=(20, 246, 330, 202)),
    dict(n=2, title="ESP32'nin altına dört tek telli kablo (NFC ve IR için)",
         need="Tek telli kablo (ör. tesisat ethernet kablosunun içinden, ~25 cm) · yan keski · "
              "kablo soyucu veya maket bıçağı",
         pre=["Bu dört kablo ESP32'nin <b>ön sırasındaki</b> 41, 40, 48, 47 pinlerini kartın "
              "altından dışarı çıkarır. Ön sıranın önünde boş delik yok, ama kart pinlerindeki "
              "siyah plastik tamponun üstünde durduğu için altında ~2,5 mm boşluk var; yatırılmış "
              "tek telli kablo oradan geçer.",
              "<b>ESP32 takılıysa önce çıkar</b>: iki ucundan sırayla, azar azar kaldır. Bu "
              "delikler kartın altında kalır; kart takılıyken kablo takılamaz.",
              "NFC ve IR istemiyorsan bu aşamayı atla; sonra eklemek istersen ESP32'yi tekrar "
              "çıkarman gerekir.",
              "Her kablo kendi sırasında (b, c, d, e) gider; kablolar birbirinin üstünden "
              "geçmez. Çok telli kablo kullanma: tek bir açık tel yandaki deliğe değer."],
         post=["Dört kablonun da ucu <b>35, 36, 37, 38. sütunlarda</b>, ESP32'nin USB ucunun "
               "solunda dışarıda kalır. Kablolar board'a düz yatmalı; kartı takınca ezilmemeli."],
         check="Multimetre süreklilik: her kablonun iki ucu arasında <b>bip</b>; yan yana iki "
               "kablo arasında <b>bip yok</b> (ör. b35 ↔ c36). Kablolar düz ve sırasında.",
         trouble="Kart takılınca yükseliyor veya pinler deliğe tam girmiyorsa bir kablo pinin "
                 "altına girmiştir: kartı çıkar, kabloyu sırasına yatır. ESP32'nin USB ucu 38. "
                 "sütunu örtüyorsa dört ucu birer sütun sola kaydır (34–37) ve bana yaz.",
         zoom=(330, 240, 380, 214)),
    dict(n=3, title="ESP32'yi büyük board'un sağına tak",
         need="ESP32-S3 N16R8 kartı (pin başlıkları lehimli)",
         pre=["Kartı tanı: bir ucunda gümüş metal kutu ve anten, öbür ucunda iki USB-C portu var. "
              "İki uzun kenarda 22'şer pin var; her pinin yanında adı yazar.",
              "<b>Arka sıra</b> denen sıra, anten ucundan başlayarak <b>3V3, 3V3, RST, 4, 5, 6, 7, "
              "15, 16 …</b> diye gider ve <b>5V, G</b> ile biter. <b>Ön sıra</b> anten ucundan "
              "<b>G, TX, RX, 1, 2, 42 …</b> diye gider. Kendi kartındaki ilk birkaç yazıyı bununla "
              "karşılaştır; farklıysa devam etmeden bana yaz.",
              "Bu yolda kart <b>ters</b> durur: <b>USB portları SOLDA, metal kutu (anten) "
              "SAĞDA</b>. Böylece 3V3 ile başlayan sıra <b>arka kenarda</b> (senden uzak), G ile "
              "başlayan sıra <b>ön kenarda</b> olur.",
              "Kartı büyük board'un <b>sağ ucuna</b>, oluğun üstüne getir: <b>arka sıranın pinleri "
              "i42 … i63</b> deliklerine, <b>ön sıranın pinleri a42 … a63</b> deliklerine; anten "
              "ucundaki ilk pinler <b>63. sütuna</b>, USB ucundaki son pinler <b>42. sütuna</b> "
              "gelsin. Aşama 2'nin kabloları kartın altında kalır.",
              "Tüm pinler deliklerin tam üstündeyken iki başparmağınla kartın iki ucuna eşit ve "
              "yavaşça bastır. Kartı sallama; pin bükülürse çıkar, düzelt, tekrar dene."],
         post=["Sarı halkalı delikler (<b>j42 … j63</b>) arka sıradaki pinlerin <b>tek boş "
               "delikleridir</b>. Arka sıradaki pinlere giden her kablo bu deliklerden birine "
               "takılır. Pinin adını her adımda ayrıca yazdım: <i>kartta yanında … yazar</i>."],
         check="Arka kenarda her pinin dışında 1 boş delik (j42 … j63) görünüyor; ön sıranın "
               "pinleri a42 … a63'te. 63. sütunda arka tarafta <b>3V3</b>, ön tarafta <b>G</b> "
               "yazan pinler var. Aşama 2'nin dört kablo ucu 35–38. sütunlarda açıkta.",
         trouble="Arka kenarda boş delik kalmıyorsa kart bir sıra arkadadır: çıkar, ön sıra a'ya "
                 "gelecek şekilde tekrar tak.",
         zoom=(330, 240, 400, 214)),
    dict(n=4, title="Firmware'i yükle (henüz hiçbir şey bağlı değil)",
         need="USB-C <b>veri</b> kablosu (yalnız şarj kablosu olmasın) · bilgisayar",
         pre=["Kabloyu kartın <b>UART</b> yazan USB-C portuna tak (bazı kopya kartlarda <b>COM</b> "
              "yazar). Kablo sola çıkar; hemen yukarı, board'un arkasına doğru kıvır.",
              "Bilgisayarda firmware'i derle ve yükle (komutlar aşağıda). Firmware yol A ile "
              "aynıdır."],
         cmds=True,
         post=["Yükleme ve test bitince <b>USB kablosunu çıkar</b>. Bundan sonra her aşamada sıra "
               "hep aynı: <b>USB çıkar → parçaları tak → kontrol et → USB tak → test et</b>."],
         check="Konsolda <code>boot: akn-one …</code> satırları, kart adı <code>devkitc1-kit</code>, "
               "<code>boot: ui_ready in … ms</code>; reset döngüsü yok. <code>storage: no card</code> "
               "ve NFC'nin bulunamadığını söyleyen satır normaldir.",
         trouble="<i>Failed to connect</i>: BOOT düğmesini basılı tut, RST'ye bir kez bas, BOOT'u "
                 "bırak, yükleme komutunu tekrar çalıştır. Port görünmüyorsa başka kablo dene. "
                 "Reset döngüsü varsa Aşama 2'nin bir kablosu yandaki sütuna değiyor olabilir.",
         zoom=(300, 222, 430, 232)),
    dict(n=5, title="Güç kabloları: 3V3 ve GND",
         need="2 kısa kablo (1 kırmızı, 1 siyah) · 1 uzun siyah kablo · multimetre",
         pre=["USB takılı değil.",
              "Bu kılavuzdaki erkek-erkek kabloların hepsi yerine tek telli kablo da kullanabilirsin: "
              "boyunu ölç, kes, iki ucundan 6–7 mm soy. Kabloyu sarıp dolama, board'a yakın yatır."],
         post=[],
         check="USB'yi tak. Multimetre <b>DC V (20 V)</b>: siyah prob − raya, kırmızı prob üst + "
               "raya → <b>3,20–3,40 V</b> (1. ve 60. sütun hizasında ayrı ayrı ölç). Alt + ray "
               "<b>0 V</b> olmalı. Kart ısınmıyor. Sonra USB'yi çıkar.",
         trouble="0 V ise kablo pinin yanındaki boş deliğe takılı değildir. Kart ısınıyor veya güç "
                 "LED'i sönüyorsa hemen USB'yi çek: kırmızı kablo bir − raya gitmiş olabilir.",
         zoom=(240, 240, 490, 214)),
    dict(n=6, title="Altı buton (oyun kolu düzeni)",
         need="6 adet 6×6 mm 4 bacaklı buton · 12 kablo (6 yeşil, 6 kısa siyah) · "
              "multimetre",
         pre=["USB takılı değil.",
              "Butonlar oyun kolu gibi dizilir: yön tuşları artı şeklinde (UP üstte, DOWN "
              "altta, LEFT ve RIGHT iki yanda); <b>OK</b> board'un sol üst "
              "köşesinde (i1, i3, g1, g3), <b>BACK</b> sol alt köşesinde (d1, d3, b1, b3). "
              "11–17. sütunlar boş kalır.",
              "Kabloları <b>yalnız adımda yazan deliklere</b> tak. Bir butonun gövdesi, bacaklarının "
              "arasındaki delikleri örter; oralara kablo girmez.",
              "<b>LEFT ve RIGHT oluğun üstüne</b> oturur: iki bacak üst yarıda (f), iki "
              "bacak alt yarıda (e). Buton bir yönde rahat oturur, öbür yönde oturmaz — zorlama, "
              "90° çevir. Bunlarda kural: <b>sol üst bacağın sütunu GPIO'ya, sağ alt bacağın "
              "sütunu GND'ye</b>.",
              "<b>UP, DOWN, OK ve BACK oluğa oturmaz</b>, tek bir yarının içine takılır. Burada yön "
              "önemlidir: multimetreyi süreklilik (bip) konumuna al, basmadan bip veren iki "
              "bacağı bul; o iki bacak <b>aynı sütuna</b> girmeli. Ters takılırsa buton hep basılı "
              "görünür (bozulmaz, 90° çevirmen yeter).",
              "Yeşil kablolar ESP32'nin arka kenarından çıkar ve üst rayların üstünden kavis "
              "yaparak butonlara gider."],
         post=[],
         check="USB'yi tak, konsolu aç. Her basışta <code>menu: sel=&lt;n&gt; \"…\"</code> satırı. "
               "DOWN/UP seçimi değiştirir, OK girer, BACK çıkar.",
         trouble="Basmadan sürekli satır akıyorsa: UP veya DOWN ters takılı (90° çevir) ya da bir "
                 "kablo GND yerine + raya gitmiş. Hiç tepki yoksa o butonun GND kablosu eksik.",
         zoom=(10, 222, 700, 236)),
    dict(n=7, title="Ekran (GMT130, 1,3\" ST7789) — butonların sağına",
         need="GMT130 ekran · 7 kablo (3'ü kısa)",
         pre=["USB takılı değil.",
              "Ekranın pinleri <b>i sırasına</b> (arka kenardan bir önceki sıra) girer, gövdesi öne "
              "doğru board'un üstüne yatar. Her pinin arkasında tek boş delik (j) kalır; kablolar "
              "oraya takılır.",
              "Ekrandaki <b>SCL</b> ve <b>SDA</b> I²C değildir; adımlardaki pinlere bağla. Ekranda "
              "CS pini yok — bu normal.",
              "VCC, GND ve BLK hemen yanındaki <b>üst raylara</b> (3V3 ve GND) gider."],
         post=["Ekran kablolarını kısa tut (15 cm'den kısa); ekran 20 MHz ile sürülür. Fazlasını "
               "sarma, kes."],
         check="USB'yi tak: konsolda <code>display: init 240x240 …</code>, ekranda menü. Menüden "
               "<b>Display Test</b>: yazı düz ve soldan sağa mı, kırmızı kırmızı mı, kenarda boşluk "
               "veya çöp var mı? Not al. <b>Burada ana cihaz hazır</b>: ESP32 + ekran + butonlar, "
               "tek board'da. Sonraki aşamaların hepsi isteğe bağlıdır.",
         trouble="Ekran karanlık: BLK kablosu (j25 → + ray) ve VCC (j20 → + ray). Arka ışık var ama "
                 "beyaz/gri: SCL/SDA/DC/RES yerlerini kontrol et. Renkler ters, görüntü aynalı veya "
                 "baş aşağı: kablolar doğru; ayar <code>menuconfig → AKN → Display</code> altında "
                 "(INVERT, BGR, MIRROR, SWAP). Ne gördüğünü yaz, birlikte ayarlarız.",
         zoom=(150, 222, 560, 268)),
    dict(n=8, title="Durum LED'i — isteğe bağlı",
         need="5 mm LED · 330 Ω direnç · 1 kablo",
         pre=["USB takılı değil.",
              "LED'in direnci GND tarafındadır (LED ile − ray arasında); akım yine aynı."],
         post=[],
         check="USB'yi tak: LED saniyede bir yanıp söner (kalp atışı).",
         trouble="LED hiç yanmıyorsa ters takılıdır (uzun bacak h34'te olmalı) — çevir yeter.",
         zoom=(300, 222, 300, 120)),
    dict(n=9, title="Buzzer (aktif) — isteğe bağlı",
         need="Aktif buzzer (altı siyah dolgulu, etiketli) · 2 kablo",
         pre=["USB takılı değil.",
              "Aktif buzzer'a direnç takılmaz; doğrudan pine bağlanır. Yazılım pasif buzzer için "
              "ton üretir; aktif buzzer'da ses <b>cızırtılı/tek perdeli</b> çıkar. Bu normal: tık "
              "ve uyarı sesleri duyulur, melodiler düzgün çalmaz.",
              "Buzzer'ın gövdesi oluğun iki yanındaki birkaç deliği örter; altına kablo "
              "gelmez."],
         post=[],
         check="USB'yi tak: her buton basışında kısa bir ses. Menüde <b>Buzzer Test</b>: "
               "<code>buzzertest: tone … Hz</code> ve ses.",
         trouble="Ses yoksa buzzer ters takılıdır (uzun/+ bacak f31'de olmalı) — çevir. Hiç "
                 "değişmeyen sürekli ses varsa bacaklardan biri yanlış sütundadır.",
         zoom=(250, 222, 360, 236)),
    dict(n=10, title="SD kart modülü (HW-203) — isteğe bağlı",
         need="HW-203 SD modülü · FAT32 biçimli SD kart · 3 kablo + 6 dişi-erkek kablo",
         pre=["USB takılı değil.",
              "Modülü board'un <b>arkasına</b>, masaya koy.",
              "Önce ESP32'den üç SPI kablosu: bunlar <b>36, 37, 38. sütunların üst yarısında</b> "
              "bir kavşak oluşturur; SD ve RC522 bu hatları buradan alır.",
              "Modülü tanı: üzerinde <b>AMS1117</b> yazan 3 bacaklı küçük regülatör varsa "
              "aşağıdaki gibi <b>5V</b> pinini kullan, 3V3 pinini boş bırak. Regülatör yoksa "
              "VCC'yi <b>üst + raya (3V3)</b> bağla.",
              "Şekildeki pin sırası örnektir. Kendi modülündeki yazıya bak: kabloyu <b>yazısı "
              "aynı olan pine</b> tak, hedef delik değişmez."],
         post=["İkinci GND pini (varsa) boş kalabilir. SD kartı modüle tak."],
         check="USB'yi tak: <code>storage: mounted sdspi total=… free=…</code>. Kartsız açılışta "
               "<code>storage: no card</code>. Menüden Storage → Write test: "
               "<code>storageapp: wtest ok bytes=…</code>.",
         trouble="Kart takılıyken <code>no card</code>: VCC doğru yerde mi (AMS1117 notu), CS kablosu "
                 "j52'de mi, kart FAT32 mi?",
         zoom=(300, 40, 420, 330)),
    dict(n=11, title="NFC — RC522 — isteğe bağlı",
         need="RC522 modülü (pin başlığı lehimli) · 7 dişi-erkek kablo · Aşama 2'nin kabloları",
         pre=["USB takılı değil.",
              "RC522'nin pin başlığı genelde ayrı gelir: 8 pinlik düz başlığı modüle lehimle.",
              "<b>RC522 yalnız 3,3 V ile çalışır.</b> 3.3V pinini 5V'a bağlama.",
              "Buradaki <b>SDA</b> da I²C değildir: SPI seçme hattıdır. <b>IRQ</b> boş kalır.",
              "SDA ve RST kabloları board'un <b>ön kenarındaki</b> a37 ve a38'e iner: oradaki "
              "sütunlar Aşama 2'de ESP32'nin altından çıkardığın 40 ve 41 pinleridir."],
         post=[],
         check="USB'yi tak: konsolda <code>nfc: rc522 version=0x..</code> — 0x91/0x92 (orijinal) "
               "veya 0x88/0x12/0xB2 (klon) iyidir. Sonra kendi NTAG/Ultralight etiketini NFC "
               "uygulamasında okut.",
         trouble="<code>version=0x00</code> veya <code>0xFF</code>: SDA (a37), RST (a38), MISO ve "
                 "3.3V'u kontrol et; Aşama 2'nin d ve e sırasındaki kablolarını süreklilikle ölç.",
         zoom=(150, 40, 560, 440)),
    dict(n=12, title="IR alıcı — isteğe bağlı",
         need="38 kHz IR alıcı modülü (3 pinli küçük kart) · 3 dişi-erkek kablo",
         pre=["USB takılı değil.",
              "Modülün + pinini <b>3V3</b>'e bağla (5V'a değil): çıkışı doğrudan ESP32'ye gider.",
              "Çıplak 3 bacaklı alıcın (VS1838B) varsa filtre parçaları gerekir: bağlantısı "
              "<code>wiring.pdf</code> Şekil 12'de."],
         post=[],
         check="USB'yi tak, IR uygulamasını aç, kendi kumandanın bir tuşuna bas: ekranda bir kod "
               "görünür.",
         trouble="Kod gelmiyorsa S/+/− sırasını modülün yazısıyla karşılaştır; S kablosu a36'da "
                 "mı? Aşama 2'nin c sırasındaki kablosunu süreklilikle ölç.",
         zoom=(130, 40, 360, 440)),
    dict(n=13, title="IR verici (doğrudan pinden) — isteğe bağlı",
         need="IR LED · 100 Ω direnç",
         pre=["USB takılı değil.",
              "Bu yolda IR LED transistörsüz, doğrudan pinden ~20 mA ile sürülür (ADR-0047). "
              "Menzil 1–3 m olur; masadaki kendi cihazın için yeter.",
              "100 Ω'dan küçük direnç kullanma: pin zorlanır."],
         post=[],
         check="USB'yi tak, IR uygulamasından bir kod gönder, telefon kamerasıyla (çoğunlukla ön "
               "kamera) IR LED'e bak: gönderirken mor/beyaz yanıp söner.",
         trouble="LED hiç yanmıyorsa IR LED ters (uzun bacak c32'de olmalı) ya da 31. sütunun GND "
                 "kablosu (a31 → alt − ray) yok. Aşama 2'nin b sırasındaki kablosunu ölç.",
         zoom=(300, 300, 160, 140)),
]


def stage_html(st):
    n = st["n"]
    full = g.svg_doc(scene(n), CORE_VIEW if n <= CORE_LAST else CANVAS)
    zx, zy, zw, zh = st["zoom"]
    zoom = g.svg_doc(scene(n), (zx, zy, zw, zh), cls="zoom")
    zoom_h = min(100.0, 186.0 * zh / zw)
    zoom = zoom.replace('class="zoom"', 'class="zoom" style="height:%.1fmm"' % zoom_h, 1)
    o = ['<section class="page"><h2>Aşama %d — %s</h2>' % (n, st["title"])]
    o.append('<div class="need"><b>Gerekenler:</b> %s</div>' % st["need"])
    o.append('<figure>%s<figcaption>Şekil %d.1 — Genel görünüm. Bu aşamada eklenenler canlı '
             'renkte ve kırmızı numaralı; önceki aşamalar soluk.</figcaption></figure>' % (full, n))
    steps = ['<li class="pre"><span class="n">•</span>%s</li>' % t for t in st.get("pre", [])]
    for k, e in enumerate(steps_of(n), 1):
        steps.append('<li><span class="n">%d</span>%s</li>' % (k, e["step"]))
    steps += ['<li class="pre"><span class="n">•</span>%s</li>' % t for t in st.get("post", [])]
    o.append('<figure>%s<figcaption>Şekil %d.2 — Yakın plan. Numaralar aşağıdaki adımlarla aynı.'
             '</figcaption></figure>' % (zoom, n))
    o.append('<h3>Adımlar</h3><ol class="steps">%s</ol>' % "".join(steps))
    if st.get("cmds"):
        o.append(g.CMDS)
    o.append('<div class="check"><b>Kontrol:</b> %s</div>' % st["check"])
    o.append('<div class="trouble"><b>Sorun olursa:</b> %s</div>' % st["trouble"])
    o.append("</section>")
    return "".join(o)


def master_table():
    rows = ["<tr><td>%d</td><td>%s</td><td>%s</td><td>%s</td><td class='cb'>☐</td></tr>"
            % (e["stage"], e["frm"], e["to"], e["kind"]) for e in ELEMENTS if e["step"]]
    return ("<table class='box'><thead><tr><th>Aşama</th><th>Nereden / parça</th><th>Nereye</th>"
            "<th>Tür</th><th>✓</th></tr></thead><tbody>%s</tbody></table>" % "".join(rows))


def build():
    o = ['<!DOCTYPE html><html lang="tr"><head><meta charset="utf-8">'
         '<title>AKN ONE — Yol B: ana cihaz tek board\'da</title><style>%s</style></head><body>'
         % g.CSS]
    o.append('<h1>AKN ONE — Yol B: ana cihaz tek board\'da</h1>')
    o.append('<p class="meta">Kart: ESP32-S3 N16R8 (DevKitC-1 pin düzeni) · Firmware: '
             '<code>scripts/build.sh --docker --kit</code> (yol A ile aynı) · Bu kılavuz kurulumun '
             '<b>ikinci yolu</b>dur: her şey <b>tek büyük board\'da</b>; SD, RC522 ve IR alıcı '
             'modülü arkada masada. Yol A (<code>assembly.pdf</code>) ESP32\'yi küçük board\'a '
             'koyar. Pin haritası iki yolda aynıdır; bu yolun iki devre farkı (aktif buzzer, '
             'transistörsüz IR verici) <code>wiring.pdf</code> Bölüm 4.10\'dadır.<br><b>Geniş '
             'kart:</b> bu yol, iki pin sırası arası 25,4 mm olan geniş ESP32 kartına ve senin '
             'yerleşimine (ekran pinleri i19…i25) göre çizildi. Kartın ön sırasının önünde boş '
             'delik yoktur; NFC ve IR\'ın dört pini, kart takılmadan önce altına yatırılan tek '
             'telli kablolarla dışarı alınır (Aşama 2). Ekranın arka ışığı hep açıktır.<br>'
             '<b>Durum:</b> bu yerleşim henüz gerçek donanımda denenmedi; ilk kurulumun aynı '
             'zamanda ilk doğrulamadır.</p>')
    o.append('<figure>%s<figcaption>Bitmiş kurulum (Aşama 13 sonu). Büyük board: solda oyun '
             'kolu düzeninde butonlar, ortada ekran, 31–38. sütunlarda buzzer, LED, SPI kavşağı '
             've IR LED, sağda ESP32 (USB solda). Arkada masada IR alıcı, RC522 ve SD.'
             '</figcaption></figure>'
             % g.svg_doc(scene(99, fade=False), CANVAS))
    o.append('<div class="warn"><b>Dört altın kural.</b> (1) Kablo takarken veya çıkarırken USB '
             '<b>takılı olmasın</b>. (2) <b>Hiçbir GPIO\'ya 5 V bağlama</b>; 5 V yalnız '
             'ESP32\'nin 5V pininden (j43) SD modülüne gider. (3) Ekran, RC522 ve IR alıcı '
             '<b>yalnız 3V3</b>. (4) Her aşamadan sonra test et; çalışmayan aşamayı '
             'geçme.</div>')
    o.append('<h3>Aşamalar</h3><ol>%s</ol>' % "".join("<li>%s</li>" % s["title"] for s in STAGES))
    o.append('<p>Aşama 1–7 ana cihazdır; 7. aşamanın sonunda cihaz çalışır. Aşama 2 isteğe '
             'bağlıdır ama NFC veya IR isteyeceksen ESP32\'den önce yapılmalıdır. Ek: tüm '
             'bağlantıların tek tablosu en sonda.</p>')
    o.append('<section class="page"><h2>Başlamadan önce</h2>')
    o.append('<h3>Breadboard nasıl çalışır?</h3>')
    o.append('<figure>%s<figcaption>Delikler içeriden metal şeritlerle gruplanmıştır. Aynı '
             'gruptaki deliklere takılan her şey birbirine bağlı olur.</figcaption></figure>'
             % g.bb_explainer())
    o.append('<p>Bu kılavuzda bir delik <b>sütun numarası + yarı</b> ile söylenir (ör. '
             '<i>20. sütun, alt yarı</i>). Parantez içindeki harf+sayı (<code>c20</code>) tam '
             'deliği verir.</p>')
    o.append('<h3>Hangi board\'a ne takılacak</h3><table><thead><tr><th>Yer</th><th>Ne</th>'
             '</tr></thead><tbody>'
             '<tr><td><b>Büyük board (830)</b>, önde</td><td>Ana cihaz: üst raylar 3V3 + GND, '
             'alt − ray GND (alt + ray boş). Solda oyun kolu düzeninde 6 buton (1–10. sütunlar), '
             'ortada ekran (pinleri i19…i25), sağda ESP32 (42–63. sütunlar, USB solda). '
             'Aradaki 31–38. sütunlar: buzzer (31), durum LED\'i (34–35), SPI kavşağı (36–38, '
             'üst yarı), ESP32\'nin altından çıkan dört hat (35–38, alt yarı), IR LED (31–32).'
             '</td></tr>'
             '<tr><td><b>Masada</b>, board\'un arkasında (isteğe bağlı)</td><td>IR alıcı modülü, '
             'RC522, SD modülü: dişi-erkek kabloyla bağlanır.</td></tr>'
             '<tr><td>Kullanılmıyor</td><td>Küçük (400) board, BC337 transistör, Super Mini\'ler, '
             'WROOM-32U, HW-131 ve LM2596 güç modülleri, Flying Fish sensörleri. Her şey '
             'ESP32\'nin USB\'sinden beslenir.</td></tr>'
             '</tbody></table>')
    n_mm = sum(1 for e in ELEMENTS if e["kind"] == "E-E")
    n_core = sum(1 for e in ELEMENTS if e["kind"] == "E-E" and e["stage"] <= CORE_LAST)
    n_fm = sum(1 for e in ELEMENTS if e["kind"] == "D-E")
    n_solid = sum(1 for e in ELEMENTS if e["kind"] == "tek telli")
    o.append('<h3>Kablolar</h3><ul><li><b>Erkek-erkek</b> (ya da boyuna kesilmiş tek telli '
             'kablo): toplam %d adet; ana cihaz için (Aşama 1–7) yalnız %d adet.</li>'
             '<li><b>Tek telli kablo</b>: ESP32\'nin altına %d adet (Aşama 2). Çok telli kablo '
             'board\'a girmez; açık bir tel yandaki deliğe değer.</li>'
             '<li><b>Dişi-erkek</b>: masadaki modüller için %d adet. Dişi ucu modülün pinine '
             'geçer.</li><li>Kabloları sarıp dolama: fazlasını kes, board\'a yakın yatır. Renkler '
             'öneridir; ama şunu mutlaka uygula: <b>kırmızı = 3V3, turuncu = 5V, siyah = '
             'GND</b>.</li></ul>' % (n_mm, n_core, n_solid, n_fm))
    o.append('<h3>Dirençleri tanı</h3><p>Renk halkalarını okumak zorsa multimetreyi Ω konumuna '
             'al ve ölç. 4 halkalı dirençlerde renkler:</p><table><thead><tr><th>Değer</th>'
             '<th>Halkalar</th><th>Yazıyla</th><th>Nerede</th></tr></thead><tbody>')
    for v, where, words in (("100 Ω", "IR verici (Aşama 13)", "kahverengi, siyah, kahverengi, altın"),
                            ("330 Ω", "Durum LED'i (Aşama 8)", "turuncu, turuncu, kahverengi, altın")):
        o.append("<tr><td><b>%s</b></td><td>%s</td><td>%s</td><td>%s</td></tr>"
                 % (v, g.band_cells(v), words, where))
    o.append('</tbody></table>')
    o.append('<h3>LED ve parça yönleri</h3><ul><li><b>LED</b>: uzun bacak +, kısa bacak −; '
             'gövdenin düz kenarı − tarafı.</li><li><b>Buzzer</b>: üstte + işareti veya uzun '
             'bacak +.</li><li><b>IR LED</b>: uzun bacak +.</li>'
             '<li>Dirençlerin yönü yoktur.</li></ul></section>')
    for st in STAGES:
        o.append(stage_html(st))
    o.append('<section class="page"><h2>Son kontrol</h2><ul>'
             '<li>Kartı 10 dakika açık bırak: reset yok, brownout yok, hiçbir parça ısınmıyor.</li>'
             '<li>Kurulumun yukarıdan bir fotoğrafını çek.</li>'
             '<li><code>wiring.pdf</code>\'in son sayfasındaki kontrol listesini doldur ve konsol '
             'çıktısıyla birlikte sakla.</li></ul>')
    o.append('<h3>Tüm bağlantılar</h3>%s</section>' % master_table())
    o.append("</body></html>\n")
    return "".join(o)


# ---------------------------------------------------------------------------------------------
# Covered holes: nothing may be plugged into a hole that a part's body lies over (AKN-1612)
# ---------------------------------------------------------------------------------------------
HOLE_RE = re.compile(r"(?<![A-Za-z0-9])([a-j])(\d{1,2})(?![0-9])")


def covered_holes():
    order = "jihgfedcba"
    cov = {}
    for name, (c, place) in BUTTON_AT.items():
        rt, rb = g.BUTTON_ROWS[place]
        span = order[order.index(rt):order.index(rb) + 1]
        legs = {(rt, c), (rt, c + 2), (rb, c), (rb, c + 2)}
        for r in span:
            if place == "straddle" and r not in (rt, rb):
                continue
            for cc in (c, c + 1, c + 2):
                if (r, cc) not in legs:
                    cov[(r, cc)] = "%s butonu" % name
    for r in ("e", "f"):
        for cc in (BUZ_COL - 1, BUZ_COL + 1):
            cov[(r, cc)] = "buzzer"
    for r in "abcdefgh":
        for cc in range(17, 28):
            cov[(r, cc)] = "ekran"
    return cov


def check_covered():
    cov = covered_holes()
    bad = []
    for e in ELEMENTS:
        if not e["step"]:
            continue
        for r, c in HOLE_RE.findall(re.sub(r"<[^>]+>", "", e["step"])):
            who = cov.get((r, int(c)))
            if who:
                bad.append("stage %d: %s%s is under the %s" % (e["stage"], r, c, who))
    if bad:
        raise SystemExit("covered holes used:\n  " + "\n  ".join(bad))


def main():
    g.check_pins()
    check_covered()
    out = Path(sys.argv[2]) if len(sys.argv) == 3 and sys.argv[1] == "--out" else OUT
    out.write_text(build(), encoding="utf-8")
    print("wrote %s (%d steps)" % (out, sum(1 for e in ELEMENTS if e["step"])))


if __name__ == "__main__":
    main()
