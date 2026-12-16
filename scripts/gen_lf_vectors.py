#!/usr/bin/env python3
"""
gen_lf_vectors.py — 125 kHz tag vectors (TASKS.md STARK-1101, STARK-1102, ADR-0034 §5) written as
test/fake/fake_lf_vectors.h.

Every vector is SPEC-DERIVED, NOT A RECORDING OF A REAL TAG. An EM4100 frame is built from a
known version byte and ID (EM4100 datasheet memory map: 9 header ones, 10 rows of 4 data bits and
even parity, 4 even column parities, a stop 0), Manchester-encoded at RF/64 or RF/32, cut to start
part-way through a frame, repeated, given +-10 % jitter per pulse and, for half of them, inverted
(the comparator's other polarity). The expectation next to each vector is what it was built from;
generation fails unless an INDEPENDENT reference decoder written here (rounding pulses to half
bits and searching the bit string, not the firmware's window thresholds and shift register)
reads the same. The IDs come from a fixed pseudo-random sequence and belong to no real tag.

STARK-1102 adds HID Prox vectors: H10301 26-bit credentials (facility and card from the same
fixed sequence) framed as the preamble 0x1D and 44 Manchester-coded data bits, sent as FSK2a at
RF/50 (whole cycles of fc/8 for a 0, fc/10 for a 1, +-8 % jitter per half), the capture starting
part-way into a frame on either half-cycle; plus a parity error, no preamble, a truncated frame, a
broken Manchester pair and a 30-bit format. Its reference rebuilds edge times and votes each
400 us bit cell over a grid of offsets (not the firmware's run-length rounding).

Usage:
  gen_lf_vectors.py            write test/fake/fake_lf_vectors.h
  gen_lf_vectors.py --check    exit 1 if the committed file differs (CI lint)
"""
import argparse
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "test/fake/fake_lf_vectors.h"

US_PER_CYCLE = 8
FAILS = ("ok", "no header", "stop bit", "row parity", "column parity")


class Lcg:
    """A fixed 32-bit LCG (Numerical Recipes constants): the vectors never change."""

    def __init__(self, seed):
        self.x = seed & 0xFFFFFFFF or 1

    def next(self):
        self.x = (self.x * 1664525 + 1013904223) & 0xFFFFFFFF
        return self.x

    def below(self, n):
        return self.next() % n


# ---- building a frame (EM4100 datasheet) --------------------------------------

def em4100_bits(version, tag_id):
    """The 64 frame bits as a '0'/'1' string, first transmitted first."""
    data = (version << 32) | tag_id
    nibbles = [(data >> (36 - 4 * i)) & 0xF for i in range(10)]
    out = "1" * 9
    for nib in nibbles:
        row = format(nib, "04b")
        out += row + str(row.count("1") % 2)
    for c in range(4):
        col = sum((nib >> (3 - c)) & 1 for nib in nibbles)
        out += str(col % 2)
    out += "0"
    assert len(out) == 64
    return out


def manchester_halves(bits, invert):
    """Half-bit levels (True = high). A 1 is high-then-low unless inverted."""
    halves = []
    for b in bits:
        one = (b == "1") != invert
        halves += [one, not one]
    return halves


def to_symbols(halves, bit_us, rng, jitter_pct):
    """Merge equal neighbouring halves into pulses, +-jitter each; + high, - low."""
    sym = []
    i = 0
    while i < len(halves):
        j = i
        while j < len(halves) and halves[j] == halves[i]:
            j += 1
        us = (j - i) * bit_us // 2
        if jitter_pct:
            span = us * jitter_pct // 100
            us += rng.below(2 * span + 1) - span
        sym.append(us if halves[i] else -us)
        i = j
    return sym


# ---- the independent reference decoder ---------------------------------------

def ref_frame(bits):
    """Check a 64-character frame: (fail index, version, id)."""
    if bits[:9] != "1" * 9:
        return 1, 0, 0
    if bits[63] != "0":
        return 2, 0, 0
    rows = [bits[9 + 5 * r: 14 + 5 * r] for r in range(10)]
    for r in rows:
        if r[:4].count("1") % 2 != int(r[4]):
            return 3, 0, 0
    for c in range(4):
        if (sum(int(r[c]) for r in rows) % 2) != int(bits[59 + c]):
            return 4, 0, 0
    value = int("".join(r[:4] for r in rows), 2)
    return 0, value >> 32, value & 0xFFFFFFFF


def ref_bits(sym, bit_us, invert):
    """Decoded runs (strings of '0'/'1'): pulses rounded to whole half bits (1 or 2 kept,
    anything else ends a run), each run read on the phase with fewer bad pairs."""
    runs, cur, prev = [], [], None
    for s in sym:
        n = round(abs(s) / (bit_us / 2))
        high = s > 0
        if n not in (1, 2) or (prev is not None and prev == high):
            if cur:
                runs.append(cur)
            cur = []
            if n not in (1, 2):
                prev = None
                continue
        cur += [high] * n
        prev = high
    if cur:
        runs.append(cur)
    out = []
    for halves in runs:
        best = None
        for phase in (0, 1):
            h = halves[phase:]
            pairs = [(h[k], h[k + 1]) for k in range(0, len(h) - 1, 2)]
            bad = sum(1 for a, b in pairs if a == b)
            if best is None or bad < best[0]:
                best = (bad, pairs)
        text = ""
        for a, b in best[1]:
            if a == b:
                out.append(text)
                text = ""
            else:
                text += "1" if a != invert else "0"
        out.append(text)
    return out


def ref_decode(sym):
    """(fail index, version, id, rate, inverted, frames, others) as the reference reads it."""
    best = None
    worst_fail = 1
    for rate in (64, 32):
        for invert in (False, True):
            found = None
            frames = others = 0
            for run in ref_bits(sym, rate * US_PER_CYCLE, invert):
                i = 0
                while i + 64 <= len(run):
                    fail, ver, tid = ref_frame(run[i:i + 64])
                    if fail:
                        worst_fail = max(worst_fail, fail)
                        i += 1
                        continue
                    if found is None:
                        found = (ver, tid)
                    if (ver, tid) == found:
                        frames += 1
                    else:
                        others += 1
                    i += 64
            if found and (best is None or frames > best[5]):
                best = (0, found[0], found[1], rate, invert, frames, others)
    if best:
        return best
    return (worst_fail, 0, 0, 0, False, 0, 0)



# ---- HID Prox: FSK2a at RF/50 (STARK-1102) --------------------------------------

HID_BIT_US = 400
HID_PREAMBLE = "00011101"
HID_FAILS = ("HID_OK", "HID_NOT_FSK", "HID_NO_PREAMBLE", "HID_MANCHESTER", "HID_PARITY")


def h10301(facility, card):
    """The 44 data bits of a 26-bit H10301 credential: bit 37 set, a sentinel at bit 26, then
    even parity over the next 12 bits, 8-bit facility, 16-bit card, odd parity over 12."""
    body = format(facility, "08b") + format(card, "016b")
    even = body[:12].count("1") % 2
    odd = 1 - body[12:].count("1") % 2
    w26 = int(str(even) + body + str(odd), 2)
    return (1 << 37) | (1 << 26) | w26


def hid_raw(data):
    """96 raw bits: the preamble, then each of the 44 data bits as 10 (1) or 01 (0)."""
    bits = format(data, "044b")
    return HID_PREAMBLE + "".join("10" if b == "1" else "01" for b in bits)


def fsk_symbols(raw, skip_us, rng, jitter_pct, drop_first):
    """Whole cycles of fc/8 (64 us, a 0) or fc/10 (80 us, a 1); a cycle takes the bit in force
    at its start. Each half +-jitter. The capture starts skip_us into the stream."""
    total = len(raw) * HID_BIT_US
    sym, t = [], 0
    while t < total:
        period = 80 if raw[t // HID_BIT_US] == "1" else 64
        if t >= skip_us:
            for sign in (1, -1):
                half = period // 2
                if jitter_pct:
                    span = half * jitter_pct // 100
                    half += rng.below(2 * span + 1) - span
                sym.append(sign * half)
        t += period
    return sym[1:] if drop_first else sym


def ref_hid(sym):
    """Independent reference: rebuild the edge times, classify each pulse pair by its period,
    vote each 400 us bit cell on every 10 us grid offset, and search the bit strings for the
    preamble and 44 Manchester pairs. (fail index, data, frames, others)."""
    t, cycles = 0, []
    for i in range(0, len(sym) - 1, 2):
        p = abs(sym[i]) + abs(sym[i + 1])
        if (sym[i] > 0) != (sym[i + 1] > 0) and 48 <= p <= 100:
            cycles.append((t + p / 2, 1 if p >= 72 else 0))
        t += p
    if not cycles:
        return (1, 0, 0, 0)
    best, worst = None, 2
    for off in range(0, HID_BIT_US, 10):
        cells = {}
        for mid, c in cycles:
            k = int((mid - off) // HID_BIT_US)
            cells.setdefault(k, []).append(c)
        if not cells:
            continue
        lo, hi = min(cells), max(cells)
        text = "".join(("1" if sum(cells[k]) * 2 > len(cells[k]) else "0") if k in cells else "x"
                       for k in range(lo, hi + 1))
        found, frames, others, i = None, 0, 0, 0
        while i + 96 <= len(text):
            if text[i:i + 8] != HID_PREAMBLE:
                i += 1
                continue
            pairs = [text[i + 8 + 2 * j: i + 10 + 2 * j] for j in range(44)]
            if any(pr not in ("10", "01") for pr in pairs):
                worst = max(worst, 3)
                i += 1
                continue
            data = int("".join(pr[0] for pr in pairs), 2)
            ok = True
            if (data >> 37) & 1 and data >> 38 == 0 and (data >> 26) & 1 and data & ~((1 << 27) - 1) == (1 << 37):
                w = format(data & 0x3FFFFFF, "026b")
                ok = w[:13].count("1") % 2 == 0 and w[13:].count("1") % 2 == 1
            if not ok:
                worst = max(worst, 4)
                i += 1
                continue
            if found is None:
                found = data
            if data == found:
                frames += 1
            else:
                others += 1
            i += 96
        if found is not None and (best is None or frames > best[2]):
            best = (0, found, frames, others)
    return best if best else (worst, 0, 0, 0)


def build_hid(rng):
    vecs = []
    for k in range(30):
        facility, card = rng.below(256), rng.below(65536)
        data = h10301(facility, card)
        repeats = 2 + rng.below(2)
        skip = (1 + rng.below(94)) * HID_BIT_US + rng.below(HID_BIT_US)
        sym = fsk_symbols(hid_raw(data) * (repeats + 1), skip, rng, 8, k % 2 == 1)
        vecs.append(dict(name="hid_%02d" % k, sym=sym, jitter=8,
                         want=(0, data, repeats), fc=facility, card=card))
    good = h10301(0x2A, 0x1234)
    bad_par = good ^ (1 << 20)                       # a facility bit: the even parity fails
    vecs.append(dict(name="hid_parity", sym=fsk_symbols(hid_raw(bad_par), 0, rng, 0, False),
                     jitter=0, want=(4, 0, 0), fc=0, card=0))
    no_pre = "".join("10" if b == "1" else "01" for b in format(good, "044b")) * 3
    vecs.append(dict(name="hid_no_preamble", sym=fsk_symbols(no_pre, 0, rng, 0, False),
                     jitter=0, want=(2, 0, 0), fc=0, card=0))
    half = hid_raw(good)[:48]
    vecs.append(dict(name="hid_truncated", sym=fsk_symbols(half, 0, rng, 0, False),
                     jitter=0, want=(2, 0, 0), fc=0, card=0))
    broken = hid_raw(good)[:40] + "11" + hid_raw(good)[42:]   # one pair made "11"
    vecs.append(dict(name="hid_manchester", sym=fsk_symbols(broken, 0, rng, 0, False),
                     jitter=0, want=(3, 0, 0), fc=0, card=0))
    long37 = (1 << 37) | (1 << 30) | 0x2345678       # a 30-bit format: length only
    vecs.append(dict(name="hid_len30", sym=fsk_symbols(hid_raw(long37) * 2, 0, rng, 0, False),
                     jitter=0, want=(0, long37, 2), fc=0, card=0))
    for v in vecs:
        got = ref_hid(v["sym"])
        if got[:3] != v["want"]:
            raise SystemExit("HID reference disagrees on %s: built %r, read %r" % (v["name"], v["want"], got))
    return vecs

# ---- the vectors ----------------------------------------------------------------

def build():
    rng = Lcg(0x1101)
    vecs = []
    for k in range(50):
        version = rng.below(256)
        tag_id = rng.next()
        rate = 64 if k % 2 == 0 else 32
        invert = (k // 2) % 2 == 1
        repeats = 2 + rng.below(2)
        start = rng.below(128)  # half-bits into the first frame
        frame = em4100_bits(version, tag_id)
        halves = manchester_halves(frame * (repeats + 1), invert)[start:]
        sym = to_symbols(halves, rate * US_PER_CYCLE, rng, 10)
        vecs.append(dict(name="em_%02d" % k, sym=sym, jitter=10,
                         want=(0, version, tag_id, rate, invert, repeats, 0)))
    # Failures: one frame each, so nothing else can decode.
    base = em4100_bits(0x5A, 0x12345678)

    def flip(bits, i):
        return bits[:i] + ("0" if bits[i] == "1" else "1") + bits[i + 1:]

    def one(name, bits, fail, rate=64, cut=None):
        halves = manchester_halves(bits, False)
        if cut is not None:
            halves = halves[:cut]
        sym = to_symbols(halves, rate * US_PER_CYCLE, rng, 0)
        vecs.append(dict(name=name, sym=sym, jitter=0, want=(fail, 0, 0, 0, False, 0, 0)))

    one("flip_data", flip(base, 20), 3)          # a data bit: its row parity fails
    one("flip_row_parity", flip(base, 13), 3)    # a row parity bit
    one("flip_col_parity", flip(base, 60), 4)    # a column parity bit
    one("stop_one", flip(base, 63), 2)           # the stop bit
    one("truncated", base, 1, cut=80)            # 40 bits: never a whole frame
    noise = [(rng.below(1900) + 100) * (1 if i % 2 == 0 else -1) for i in range(200)]
    vecs.append(dict(name="noise", sym=noise, jitter=0, want=(1, 0, 0, 0, False, 0, 0)))
    two = em4100_bits(0x01, 0xCAFEF00D) + em4100_bits(0x01, 0xCAFEF00D)
    sym = to_symbols(manchester_halves(two, False), 512, rng, 0)
    vecs.append(dict(name="exact_two", sym=sym, jitter=0, want=(0, 0x01, 0xCAFEF00D, 64, False, 2, 0)))
    for v in vecs:
        got = ref_decode(v["sym"])
        if got != v["want"]:
            raise SystemExit("reference disagrees on %s: built %r, read %r" % (v["name"], v["want"], got))
    return vecs


def render():
    vecs = build()
    out = [
        "/* Generated by scripts/gen_lf_vectors.py — do not edit.",
        " * SPEC-DERIVED, NOT A RECORDING OF A REAL TAG (ADR-0034 §5): EM4100 frames built from known",
        " * version bytes and IDs, Manchester-encoded at RF/64 and RF/32, cut part-way into a frame,",
        " * repeated, +-10 % jitter per pulse, half of them inverted; plus single frames with one bit",
        " * flipped, a truncated frame and noise. Each expectation is what the vector was built from,",
        " * and the independent reference decoder in the generator reads the same. Host tests only. */",
        "/* clang-format off */",
        "#pragma once",
        "",
        "#include <stdbool.h>",
        "#include <stddef.h>",
        "#include <stdint.h>",
        "#include \"em4100.h\"",
        "#include \"hid_prox.h\"",
        "",
        "typedef struct {",
        "    const char *name;",
        "    const lf_sym_t *sym;",
        "    uint16_t n;",
        "    uint8_t jitter_pct;",
        "    em4100_fail_t fail;  /* EM4100_OK: the fields below are the tag */",
        "    uint8_t version;",
        "    uint32_t id;",
        "    uint8_t rate;",
        "    bool inverted;",
        "    uint16_t frames;",
        "} fake_lf_em_vec_t;",
        "",
    ]
    for i, v in enumerate(vecs):
        out.append("static const lf_sym_t k_lf_%d[%d] = {" % (i, len(v["sym"])))
        for j in range(0, len(v["sym"]), 12):
            out.append("    " + ", ".join(str(x) for x in v["sym"][j:j + 12]) + ",")
        out.append("};")
    out.append("")
    out.append("static const fake_lf_em_vec_t k_lf_em_vecs[] = {")
    enum = ("EM4100_OK", "EM4100_NO_HEADER", "EM4100_STOP", "EM4100_ROW_PARITY", "EM4100_COL_PARITY")
    for i, v in enumerate(vecs):
        fail, ver, tid, rate, inv, frames, _ = v["want"]
        out.append('    {"%s", k_lf_%d, %d, %d, %s, 0x%02Xu, 0x%08Xu, %d, %s, %d},'
                   % (v["name"], i, len(v["sym"]), v["jitter"], enum[fail], ver, tid, rate,
                      "true" if inv else "false", frames))
    out.append("};")
    out.append("#define FAKE_LF_EM_VECS (sizeof k_lf_em_vecs / sizeof k_lf_em_vecs[0])")
    out.append("")
    hvecs = build_hid(Lcg(0x1102))
    out += [
        "typedef struct {",
        "    const char *name;",
        "    const lf_sym_t *sym;",
        "    uint16_t n;",
        "    uint8_t jitter_pct;",
        "    hid_fail_t fail;    /* HID_OK: the fields below are the frame */",
        "    uint64_t data;      /* the 44 data bits */",
        "    uint8_t facility;   /* H10301 */",
        "    uint16_t card;",
        "    uint16_t frames;",
        "} fake_lf_hid_vec_t;",
        "",
    ]
    for i, v in enumerate(hvecs):
        out.append("static const lf_sym_t k_lf_hid_%d[%d] = {" % (i, len(v["sym"])))
        for j in range(0, len(v["sym"]), 16):
            out.append("    " + ", ".join(str(x) for x in v["sym"][j:j + 16]) + ",")
        out.append("};")
    out.append("")
    out.append("static const fake_lf_hid_vec_t k_lf_hid_vecs[] = {")
    for i, v in enumerate(hvecs):
        fail, data, frames = v["want"]
        out.append('    {"%s", k_lf_hid_%d, %d, %d, %s, 0x%011Xu, %d, %d, %d},'
                   % (v["name"], i, len(v["sym"]), v["jitter"], HID_FAILS[fail], data, v["fc"],
                      v["card"], frames))
    out.append("};")
    out.append("#define FAKE_LF_HID_VECS (sizeof k_lf_hid_vecs / sizeof k_lf_hid_vecs[0])")
    out.append("")
    return "\n".join(out)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--check", action="store_true")
    args = ap.parse_args(argv)
    text = render()
    if args.check:
        if not OUT.exists() or OUT.read_text() != text:
            print("STALE: %s — run scripts/gen_lf_vectors.py" % OUT, file=sys.stderr)
            return 1
        return 0
    OUT.write_text(text)
    return 0


if __name__ == "__main__":
    sys.exit(main())
