#!/usr/bin/env python3
"""
test_emu.py — run the production firmware in Espressif's esp-emulator and
check a scenario against its serial log (Tier 3, docs/VALIDATION.md).

The firmware is the exact artifact CI builds (build/merged-binary.bin): no
test build, no simulator conditional. Two things come from outside it:

  * Key presses. esp-emu models the ESP32-S3's GPIO controller but offers no
    way to drive an external pad, so a scenario's presses are injected with
    GDB (esp-emu's documented breakpoint + `set var` + continue technique) at
    the input service's sampling boundary: a breakpoint inside
    input_core_update() rewrites its `raw_bitmap` argument while `now_ms`
    (emulated milliseconds) lies in a press window. Everything downstream —
    debounce/long/repeat core, event publishing, `key:` logs, event bus, UI,
    menu, app lifecycle, rendering over emulated GP-SPI/GDMA — is the
    production code. The pad -> bitmap step is host-tested instead
    (test/host/test_input_sample.c); electrical wiring is a HIL check.
  * Time. The GDB loop runs until `now_ms` reaches the scenario's `end_ms`,
    so schedules are in emulated time and independent of host speed.

Scenario files (test/emu/*.toml):

  name = "emu-v0-boot-and-menu"
  end_ms = 3500                         # emulated ms to run
  presses = [ { key = "DOWN", at_ms = 400, hold_ms = 60 } ]
  expect = [ "boot: ui_ready in ", 'menu: sel=1 "Buzzer Test"' ]  # in order
  expect_re = [ 'wtest ok .* frames=[1-9]' ]
                                        # optional; regular expressions, in order,
                                        # after the `expect` lines — for counts
                                        # that must be non-zero, never durations
  expect_anywhere = [ "irapp: sent lab_raw.ir" ]
                                        # optional; each line must appear, in any
                                        # position — for a line another task prints
                                        # concurrently with an `expect` line, whose
                                        # relative order is scheduling, not behaviour
  forbid = [ "panic:" ]                 # optional; added to DEFAULT_FORBID
  forbid_after = [ { after = "ui: chord reserved", text = "app: start" } ]
                                        # optional; text must not follow the
                                        # first line containing `after`
  forbid_between = [ { after = "storage: ejected", before = "mount requested",
                       text = "storage: mounted" } ]
                                        # optional; text must not appear between
                                        # the first `after` line and the next
                                        # `before` line
  heap_min = 200000                     # optional; first `diag: heap=` gate
  heap_delta_max = 1024                 # optional; first vs last akn_diag heap
  mem_min = 200000                      # optional; every `diag: mem <when> int=<n>
                                        # int_min=<n> ...` line (ADR-0031) must read
                                        # int and int_min >= mem_min (internal RAM
                                        # only — PSRAM never counts)
  mem_medium_transient = "<why>"        # optional, test images only (ADR-0035 addendum):
                                        # int_min is gated at the `boot` point only, int at
                                        # every point; after boot the all-time minimum is the
                                        # flash-FAT test medium's mount transient, and it must
                                        # not move again (no new low at any later point)
  mem_points = [ "boot", "wifi-open" ]  # optional; each `diag: mem <when>` point
                                        # must appear at least once
  stable_re = [ { re = 'diag: mem wifi-stop int=([0-9]+)', min_count = 3,
                  max_spread = 512 } ]  # optional; every match's first group, as a
                                        # number, within max_spread of the others,
                                        # and at least min_count matches (leaks)
  wall_limit_s = 1500                   # optional; host wall-clock cap (default 600)
  control = [ { at_ms = 2500, command = "reset" } ]
                                        # optional. "reset" ends the current phase
                                        # at at_ms and reboots: the next phase is
                                        # a new esp-emu run over the same flash
                                        # image (saved with --save-state, so NVS
                                        # survives; the 0.44.0 GDB stub does not
                                        # survive an in-process chip reset).
                                        # Other commands ("erase-region <off>
                                        # <len>") go to the esp-emu control
                                        # channel at at_ms. end_ms applies to the
                                        # last phase; presses / pokes / control
                                        # take an optional `phase` (default 0).
  soft_resets = 1                       # optional (ADR-0044): resets the firmware does
  reset_by_ms = 60000                   # itself (esp_restart) within this phase. Each
                                        # restarts emulated time; GDB counts boots by
                                        # now_ms going back, and presses / pokes take an
                                        # optional `boot` (default 0). Every boot before
                                        # the last must reset by reset_by_ms (required
                                        # with soft_resets), or the schedule ends there;
                                        # end_ms applies to the last boot. GDB's stub
                                        # survives an in-process reset on esp-emu 1.5.
  rmt_loopback = "0:4"                  # optional; esp-emu --rmt-loopback TX:RX — the
                                        # first RMT TX channel's baseband into the
                                        # first RX channel (the S3's RX channels are
                                        # 4-7; esp-emu >= 1.x checks it, 0.44.0 took
                                        # "0:2"; ADR-0019 §2: no carrier, no light)
  uart1_peer = "echo"                   # optional, production image only: esp-emu
                                        # --uart1-tcp on a free port, and a host-side
                                        # peer that connects to it and sends back every
                                        # byte it receives (AKN-0705). The scenario
                                        # fails if the peer cannot connect
  image = "storage"                     # optional; the firmware it needs (below)
  pokes = [ { at_ms = 2500, var = "emu_medium_present", value = 0 } ]
                                        # optional, test images only: a global of
                                        # that image's fakes set over GDB once
                                        # emulated time reaches at_ms (each image
                                        # has its own list, POKE_VARS)
  (always: every `diag:` line carrying drops= must read drops=0)

Images (ADR-0018, ADR-0032, ADR-0033, ADR-0053): "production" (default) is build/merged-binary.bin;
"storage" is the emulator storage test image build/emu-storage/ — the same
firmware with the storage medium replaced by internal-flash FAT, whose
scenarios live in test/emu/storage/; "radio" is the radio test image
build/emu-radio/ — the same firmware with the Wi-Fi and BLE transports and the
BLE advertising port replaced by fakes and the storage medium by the storage
image's own flash-FAT substitute (ADR-0032, ADR-0033, ADR-0053), whose
scenarios live in test/emu/radio/; "lf" is the LF test
image build/emu-lf/ — the LF module transport, the module EEPROM transport and the medium
replaced (ADR-0035), whose scenarios live in test/emu/lf/; "usb" is the USB test image
build/emu-usb/ — the USB transport (a fake host) and the medium replaced (ADR-0037), whose
scenarios live in test/emu/usb/; "fwupdate" is the firmware-update test image
build/emu-fwupdate/ — the staging volume's MSC component replaced by a fake host (ADR-0044),
whose scenarios live in test/emu/fwupdate/. A scenario run
against another image fails. Memory figures from a test image are integration
evidence for that image only, never for production (ADR-0031 §6).

esp-emu 1.5 needs the application ELF on its command line (`--elf`) to intercept
the BLE controller symbols and provide the emulated radio; without it the
controller spins until the task watchdog fires. `--elf` defaults to the image's
ELF (see IMAGES); the stub in test/host keeps the host build free of emulator
code. esp-emu's own bracketed host diagnostics (`[INFO  cli::run] ...`) are
dropped before scenario assertions; a runtime firmware abort emits an
unbracketed `Firmware abort:` line that stays forbidden.

Usage:
  test_emu.py [--image production|storage|radio|lf|usb|fwupdate] [--emu PATH] [--gdb PATH]
              [--firmware BIN] [--elf ELF] [--log-dir DIR] [scenario.toml ...]
              (default: test/emu/*.toml, test/emu/storage/*.toml or
              test/emu/radio/*.toml or test/emu/lf/*.toml or test/emu/usb/*.toml)

Exit status: 0 when every scenario passes, 1 otherwise, 2 on a setup error.
"""
import argparse
import glob
import os
import re
import shutil
import socket
import subprocess
import sys
import threading
import time
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
KEYS = ("UP", "DOWN", "LEFT", "RIGHT", "OK", "BACK")  # akn_key_t order = bit order
DEFAULT_FORBID = ("panic:", "Guru Meditation", "ui: render failed", "abort() was called",
                  "Backtrace:", "Firmware abort")
END_MARK = "AKN-EMU-END"
# esp-emu writes its own host diagnostics to the same stream as the firmware's
# serial output: "[INFO  cli::run] ...", "[WARN  machine] ...", etc. They are
# never firmware output; the emulator may print one in the middle of a UART
# line (both share stdout), so the whole diagnostic including its newline is
# removed, which rejoins the serial fragments. The emulator's runtime abort
# line "Firmware abort: ..." is unbracketed and still forbidden.
EMU_HOST_DIAG_RE = re.compile(
    r"\[(?:INFO|WARN|ERROR|DEBUG|TRACE)\s+\S+\][^\r\n]*(?:\r?\n)?")
INJECT_SOURCE = ROOT / "components/akn_input/input_core.c"
WALL_LIMIT_S = 600
IMAGES = {
    "production": ("build/merged-binary.bin", "build/akn-one.elf", "test/emu/*.toml"),
    "storage": ("build/emu-storage/merged-binary.bin",
                "build/emu-storage/akn-one-emu-storage.elf", "test/emu/storage/*.toml"),
    "radio": ("build/emu-radio/merged-binary.bin",
              "build/emu-radio/akn-one-emu-radio.elf", "test/emu/radio/*.toml"),
    "lf": ("build/emu-lf/merged-binary.bin",
           "build/emu-lf/akn-one-emu-lf.elf", "test/emu/lf/*.toml"),
    "usb": ("build/emu-usb/merged-binary.bin",
            "build/emu-usb/akn-one-emu-usb.elf", "test/emu/usb/*.toml"),
    "fwupdate": ("build/emu-fwupdate/merged-binary.bin",
                 "build/emu-fwupdate/akn-one-emu-fwupdate.elf", "test/emu/fwupdate/*.toml"),
}


def inject_line():
    """First statement line of input_core_update(): after the windowed
    `entry`, where `raw_bitmap` and `now_ms` are live and writable."""
    lines = INJECT_SOURCE.read_text().splitlines()
    for i, line in enumerate(lines):
        if re.match(r"^size_t input_core_update\(", line):
            for j in range(i, len(lines)):
                if lines[j].strip() == "{":
                    for k in range(j + 1, len(lines)):
                        if lines[k].strip():
                            return k + 1  # 1-based
    raise SystemExit("cannot find input_core_update() in %s" % INJECT_SOURCE)


STORAGE_POKE_VARS = (
    "emu_medium_present", "emu_medium_formatted",  # the test medium's switches
    "emu_nfc_tag", "emu_nfc_fault",  # the fake PN532 transport's (ADR-0020 §3)
    "emu_mod_slot0", "emu_mod_slot1", "emu_mod_fault",  # fake 24C02's (ADR-0021 §6)
    "emu_mod_traffic",  # test-only SPI traffic on a claimed slot (AKN-0503)
    "emu_sg_chip", "emu_sg_carrier_khz", "emu_sg_level", "emu_sg_scene", "emu_sg_own_rx",
    "emu_sg_fault",  # the fake CC1101's (ADR-0022 §3)
    "emu_lab_ext_pin", "emu_lab_ext_mode", "emu_lab_ext_hz", "emu_lab_ext_duty",
    "emu_lab_wire", "emu_lab_fault",  # the test pad model's (ADR-0023 §9)
    "emu_lab_i2c_devs", "emu_lab_i2c_fault",  # ... and its I2C bus's (AKN-0704)
    "emu_lab_uart", "emu_lab_uart_baud", "emu_lab_uart_fmt",  # ... and its UART peer's
    "emu_lab_spi")  # ... and its SPI device's (AKN-0706)
# The radio test image's fakes (ADR-0032): nothing else can be poked there.
RADIO_POKE_VARS = ("emu_wifi_scene", "emu_ble_scene",  # the radio fakes (ADR-0032)
                   "emu_wps_scene",  # the WPS air port fake (ADR-0082)
                   "emu_medium_present", "emu_medium_formatted")  # its medium (ADR-0033)
# The LF test image's fakes (ADR-0035): its transport, the module's 24C02 and the medium.
LF_POKE_VARS = ("emu_lf_scene",  # the fake LF transport
                "emu_mod_slot0", "emu_mod_slot1", "emu_mod_fault",  # the fake 24C02's
                "emu_medium_present", "emu_medium_formatted")  # the medium's
# The USB test image's fakes (ADR-0037): the host model and the medium.
USB_POKE_VARS = ("emu_usb_scene", "emu_usb_after",  # the fake host
                 "emu_medium_present", "emu_medium_formatted")  # the medium's
# The fwupdate test image's fake host (ADR-0044): which seeded file it stages.
FWUPDATE_POKE_VARS = ("emu_fw_file",)
POKE_VARS = {"storage": STORAGE_POKE_VARS, "radio": RADIO_POKE_VARS, "lf": LF_POKE_VARS,
             "usb": USB_POKE_VARS, "fwupdate": FWUPDATE_POKE_VARS}


def control_shell(port, command):
    """A GDB `shell` line that sends one command to esp-emu's control channel.
    Fire and forget: GDB holds the CPU at the breakpoint while the shell runs,
    so the emulator only reads (and answers) the command once it resumes."""
    return ("shell python3 -c \"import socket; s = socket.create_connection(('127.0.0.1', %d)); "
            "s.sendall(b'%s\\n'); s.close()\"" % (port, command))


def gdb_script(scenario, port, control_port=0):
    """The GDB schedule for one phase (see split_phases)."""
    pokes = scenario.get("pokes", [])
    control = [c for c in scenario.get("control", []) if c["command"] != "reset"]
    image = scenario.get("image", "production")
    if pokes and image not in POKE_VARS:
        raise SystemExit("%s: pokes need a test image (storage, radio or lf)" % scenario["name"])
    out = [
        "set pagination off",
        "set confirm off",
        "set height 0",
        "target remote 127.0.0.1:%d" % port,
        "break input_core.c:%d" % inject_line(),
        "continue",
    ]
    # One GDB convenience variable per poke: it fires once, at the first
    # breakpoint hit at or after at_ms.
    out += ["set $poke%d = 0" % i for i in range(len(pokes))]
    out += ["set $ctl%d = 0" % i for i in range(len(control))]
    boots = int(scenario.get("soft_resets", 0))
    if boots:
        if "reset_by_ms" not in scenario:
            raise SystemExit("%s: soft_resets needs reset_by_ms" % scenario["name"])
        # ADR-0044: a reset the firmware does itself restarts emulated time.
        out += ["set $boot = 0", "set $last = 0"]
        out.append("while ($boot < %d && now_ms < %d) || ($boot >= %d && now_ms < %d)"
                   % (boots, int(scenario["reset_by_ms"]), boots, int(scenario["end_ms"])))
        out += ["  if now_ms < $last", "    set $boot = $boot + 1", "  end",
                "  set $last = now_ms"]
    else:
        out.append("while now_ms < %d" % int(scenario["end_ms"]))

    def when(x):
        """The extra condition that keeps a press or a poke to its own boot."""
        if not boots:
            if "boot" in x:
                raise SystemExit("%s: `boot` needs soft_resets" % scenario["name"])
            return ""
        return " && $boot == %d" % int(x.get("boot", 0))
    for i, c in enumerate(control):
        out += [
            "  if $ctl%d == 0 && now_ms >= %d" % (i, int(c["at_ms"])),
            "    " + control_shell(control_port, c["command"]),
            "    set $ctl%d = 1" % i,
            "  end",
        ]
    for i, poke in enumerate(pokes):
        if poke["var"] not in POKE_VARS[image]:
            raise SystemExit("%s: unknown poke variable %r" % (scenario["name"], poke["var"]))
        out += [
            "  if $poke%d == 0 && now_ms >= %d%s" % (i, int(poke["at_ms"]), when(poke)),
            "    set var %s = %d" % (poke["var"], int(poke["value"])),
            "    set $poke%d = 1" % i,
            "  end",
        ]
    for p in scenario.get("presses", []):
        key = p["key"].upper()
        if key not in KEYS:
            raise SystemExit("%s: unknown key %r" % (scenario["name"], key))
        start = int(p["at_ms"])
        end = start + int(p.get("hold_ms", 60))
        out += [
            "  if now_ms >= %d && now_ms < %d%s" % (start, end, when(p)),
            "    set var raw_bitmap = raw_bitmap | %d" % (1 << KEYS.index(key)),
            "  end",
        ]
    out += [
        "  continue",
        "end",
        'printf "%s %%u\\n", now_ms' % END_MARK,
        "delete",
        "detach",
        "quit",
    ]
    return "\n".join(out) + "\n"


def split_phases(scenario):
    """One scenario dict per phase: phase k ends at the at_ms of the k-th
    "reset" (the last at end_ms) and holds the presses, pokes and other
    control commands whose `phase` is k."""
    resets = sorted((int(c.get("phase", 0)), int(c["at_ms"]))
                    for c in scenario.get("control", []) if c["command"] == "reset")
    for k, (phase, _) in enumerate(resets):
        if phase != k:
            raise SystemExit("%s: reset %d must be in phase %d" % (scenario["name"], k, k))
    phases = []
    for k in range(len(resets) + 1):
        one = {key: v for key, v in scenario.items() if key not in ("presses", "pokes", "control")}
        one["end_ms"] = resets[k][1] if k < len(resets) else int(scenario["end_ms"])
        for key in ("presses", "pokes", "control"):
            one[key] = [x for x in scenario.get(key, [])
                        if int(x.get("phase", 0)) == k and x.get("command") != "reset"]
        phases.append(one)
    return phases


def validate_uart1(scenario):
    """`uart1_peer` is "echo" and needs the production image (the test image's lab transport has
    its own UART peer, so nothing would be on the bridge). Returns the peer's kind or None."""
    kind = scenario.get("uart1_peer")
    if kind is None:
        return None
    if kind != "echo":
        raise SystemExit("%s: uart1_peer must be \"echo\"" % scenario["name"])
    if scenario.get("image", "production") != "production":
        raise SystemExit("%s: uart1_peer needs the production image" % scenario["name"])
    return kind


class Uart1Peer(threading.Thread):
    """The host side of esp-emu's --uart1-tcp bridge: connects to the port the emulator listens
    on, and sends back every byte it receives. It never sends anything of its own, so a round trip
    is the firmware's own doing. `connected` stays False when the emulator never accepted."""

    def __init__(self, port, connect_s=60.0):
        super().__init__(daemon=True)
        self.port = port
        self.connect_s = connect_s
        self.connected = False
        self.echoed = 0
        self._stop_flag = threading.Event()
        self._sock = None

    def run(self):
        deadline = time.monotonic() + self.connect_s
        while not self._stop_flag.is_set() and time.monotonic() < deadline:
            try:
                self._sock = socket.create_connection(("127.0.0.1", self.port), timeout=1.0)
                break
            except OSError:
                time.sleep(0.05)
        if self._sock is None:
            return
        self.connected = True
        self._sock.settimeout(0.2)
        while not self._stop_flag.is_set():
            try:
                data = self._sock.recv(4096)
            except socket.timeout:
                continue
            except OSError:
                break
            if not data:
                break
            try:
                self._sock.sendall(data)
            except OSError:
                break
            self.echoed += len(data)
        self._sock.close()

    def stop(self):
        self._stop_flag.set()
        self.join(timeout=5)


def emu_command(args, scenario, firmware, port, control_port, wall, save_state, uart1_port=None):
    """The esp-emu command line for one phase."""
    cmd = [args.emu, "--chip", "esp32s3", "--firmware", firmware,
           "--log-color", "never", "--gdb", str(port), "--gdb-halt",
           "--control-tcp", "127.0.0.1:%d" % control_port, "--timeout", "%ds" % wall]
    # esp-emu 1.5 models the BLE controller by intercepting the ELF's BT
    # symbols; without it btdm_controller spins until the task watchdog fires.
    elf = getattr(args, "elf", None)
    if elf:
        cmd += ["--elf", elf]
    loop = scenario.get("rmt_loopback")
    if loop is not None:
        if not re.match(r"^\d+:\d+$", str(loop)):
            raise SystemExit("%s: rmt_loopback must be \"TX:RX\"" % scenario["name"])
        cmd += ["--rmt-loopback", str(loop)]
    if uart1_port is not None:
        cmd += ["--uart1-tcp", "127.0.0.1:%d" % uart1_port]
    if save_state:
        cmd.append("--save-state")
    return cmd


def image_mismatch(scenario, image):
    """Failure message when a scenario needs another firmware image, else None."""
    want = scenario.get("image", "production")
    if want not in IMAGES:
        return "unknown image %r" % want
    if want != image:
        return "scenario needs the %s image, runner has the %s image" % (want, image)
    return None


def check_log(scenario, log, gdb_log):
    """List of failure messages (empty = pass). gdb_log None: no GDB schedule ran
    (a capture from real hardware, scripts/check_hw_log.py), so none is checked."""
    failures = []
    if gdb_log is not None and END_MARK not in gdb_log:
        failures.append("GDB schedule did not reach end_ms=%s (gdb log tail: %s)"
                        % (scenario["end_ms"], gdb_log.strip().splitlines()[-3:]))
    lines = EMU_HOST_DIAG_RE.sub("", log).splitlines()
    pos = 0
    for want in scenario.get("expect", []):
        for i in range(pos, len(lines)):
            if want in lines[i]:
                pos = i + 1
                break
        else:
            failures.append("expected, in order, but not found: %r" % want)
            break
    for want in scenario.get("expect_re", []):
        rx = re.compile(want)
        for i in range(pos, len(lines)):
            if rx.search(lines[i]):
                pos = i + 1
                break
        else:
            failures.append("expected regex, in order, but not matched: %r" % want)
            break
    # Lines two tasks print concurrently: each must appear, in any position.
    for want in scenario.get("expect_anywhere", []):
        if not any(want in line for line in lines):
            failures.append("expected somewhere, but not found: %r" % want)
    for bad in tuple(scenario.get("forbid", ())) + DEFAULT_FORBID:
        hit = next((line for line in lines if bad in line), None)
        if hit is not None:
            failures.append("forbidden output %r: %s" % (bad, hit.strip()))
    # Every akn_diag line reports drops=0 (ROADMAP V0.1 exit 3, AKN-0109).
    for line in lines:
        m = re.search(r"diag: .*\bdrops=(\d+)", line)
        if m and int(m.group(1)) != 0:
            failures.append("event drops reported: %s" % line.strip())
    for rule in scenario.get("forbid_after", []):
        anchor = next((i for i, line in enumerate(lines) if rule["after"] in line), None)
        if anchor is None:
            failures.append("forbid_after anchor not found: %r" % rule["after"])
            continue
        hit = next((line for line in lines[anchor + 1:] if rule["text"] in line), None)
        if hit is not None:
            failures.append("%r after %r: %s" % (rule["text"], rule["after"], hit.strip()))
    for rule in scenario.get("forbid_between", []):
        start = next((i for i, line in enumerate(lines) if rule["after"] in line), None)
        if start is None:
            failures.append("forbid_between anchor not found: %r" % rule["after"])
            continue
        end = next((i for i in range(start + 1, len(lines)) if rule["before"] in lines[i]), None)
        if end is None:
            failures.append("forbid_between end not found: %r" % rule["before"])
            continue
        hit = next((line for line in lines[start + 1:end] if rule["text"] in line), None)
        if hit is not None:
            failures.append("%r between %r and %r: %s" % (rule["text"], rule["after"],
                                                         rule["before"], hit.strip()))
    if "heap_delta_max" in scenario:
        # akn_diag's periodic lines (they carry min=), not main's boot line
        heaps = [int(m.group(1)) for m in re.finditer(r"diag: heap=(\d+) min=", log)]
        if len(heaps) < 2:
            failures.append("heap_delta_max needs two akn_diag lines, found %d" % len(heaps))
        else:
            delta = abs(heaps[-1] - heaps[0])
            if delta > int(scenario["heap_delta_max"]):
                failures.append("heap moved %d B (%d -> %d), more than %s" % (
                    delta, heaps[0], heaps[-1], scenario["heap_delta_max"]))
            else:
                print("    heap %d -> %d B (delta %d <= %s)" % (
                    heaps[0], heaps[-1], delta, scenario["heap_delta_max"]))
    failures += check_memory(scenario, log)
    if "heap_min" in scenario:
        m = re.search(r"diag: heap=(\d+)", log)
        if not m:
            failures.append("no `diag: heap=` line")
        elif int(m.group(1)) < int(scenario["heap_min"]):
            failures.append("diag: heap=%s is below %s" % (m.group(1), scenario["heap_min"]))
        else:
            print("    diag: heap=%s (>= %s)" % (m.group(1), scenario["heap_min"]))
    return failures


MEM_LINE = re.compile(r"diag: mem (\S+) int=(\d+) int_min=(\d+)")


def check_memory(scenario, log):
    """mem_min / mem_points / stable_re (ADR-0031): internal-RAM gates on the
    `diag: mem` lines, and leak checks across repeated lifecycles."""
    failures = []
    points = [(m.group(1), int(m.group(2)), int(m.group(3))) for m in MEM_LINE.finditer(log)]
    if "mem_min" in scenario:
        floor = int(scenario["mem_min"])
        if not points:
            failures.append("mem_min needs `diag: mem` lines, found none")
        transient = scenario.get("mem_medium_transient")
        if transient is not None and scenario.get("image", "production") == "production":
            failures.append("mem_medium_transient is for the test images' flash-FAT medium only")
            transient = None
        for when, free, low in points:
            gated_low = transient is None or when == "boot"
            if free < floor or (gated_low and low < floor):
                failures.append("diag: mem %s int=%d int_min=%d is below %d"
                                % (when, free, low, floor))
        later = [p[2] for p in points if p[0] != "boot"]
        if transient is not None and later and max(later) != min(later):
            failures.append("int_min moved after the medium's mount: %s (a new low, not the "
                            "medium's transient)" % sorted(set(later)))
        if points and transient is None:
            print("    diag: mem %d points, lowest int_min=%d (>= %d)"
                  % (len(points), min(p[2] for p in points), floor))
        elif points:
            print("    diag: mem %d points, lowest int=%d (>= %d); boot int_min=%s; int_min after "
                  "the medium's mount %s, unchanged (%s)"
                  % (len(points), min(p[1] for p in points), floor,
                     [p[2] for p in points if p[0] == "boot"], sorted(set(later)), transient))
    seen = {p[0] for p in points}
    for want in scenario.get("mem_points", []):
        if want not in seen:
            failures.append("no `diag: mem %s` line" % want)
    for rule in scenario.get("stable_re", []):
        values = [int(m.group(1)) for m in re.finditer(rule["re"], log)]
        need = int(rule.get("min_count", 2))
        if len(values) < need:
            failures.append("stable_re %r matched %d times, needs %d"
                            % (rule["re"], len(values), need))
            continue
        spread = max(values) - min(values)
        if spread > int(rule["max_spread"]):
            failures.append("stable_re %r spread %d > %s: %s"
                            % (rule["re"], spread, rule["max_spread"], values))
        else:
            print("    stable %r: %d matches, spread %d (<= %s)"
                  % (rule["re"], len(values), spread, rule["max_spread"]))
    return failures


def free_port():
    with socket.socket() as s:
        s.bind(("127.0.0.1", 0))
        return s.getsockname()[1]


def run_scenario(path, args):
    scenario = tomllib.loads(Path(path).read_text())
    name = scenario.get("name") or Path(path).stem
    scenario["name"] = name
    mismatch = image_mismatch(scenario, args.image)
    if mismatch:
        print("FAIL: %s — %s" % (name, mismatch), file=sys.stderr)
        return False
    log_path = Path(args.log_dir) / (name + ".log")
    gdb_path = Path(args.log_dir) / (name + ".gdb.log")
    wall = int(scenario.get("wall_limit_s", WALL_LIMIT_S))
    phases = split_phases(scenario)
    validate_uart1(scenario)
    firmware = args.firmware
    if len(phases) > 1:
        # One flash image for every phase: esp-emu --save-state writes the
        # flash (NVS included) back into it when the run ends.
        firmware = str(Path(args.log_dir) / (name + ".flash.bin"))
        shutil.copyfile(args.firmware, firmware)
    print("=== %s" % name, flush=True)
    started = time.monotonic()
    log_path.write_text("")
    gdb_path.write_text("")
    peer_failures = []
    for k, phase in enumerate(phases):
        port = free_port()
        control_port = free_port()
        script_path = Path(args.log_dir) / ("%s.%d.gdb" % (name, k))
        script_path.write_text(gdb_script(phase, port, control_port))
        peer = None
        uart1_port = None
        if scenario.get("uart1_peer"):
            uart1_port = free_port()
            peer = Uart1Peer(uart1_port)
            peer.start()
        cmd = emu_command(args, scenario, firmware, port, control_port, wall, len(phases) > 1,
                          uart1_port)
        with open(log_path, "a") as log_f, open(gdb_path, "a") as gdb_f:
            log_f.write("--- phase %d ---\n" % k)
            log_f.flush()
            emu = subprocess.Popen(cmd, stdout=log_f, stderr=subprocess.STDOUT,
                                   stdin=subprocess.DEVNULL)
            try:
                time.sleep(0.5)
                subprocess.run([args.gdb, "-q", "-batch", "-x", str(script_path), args.elf],
                               stdout=gdb_f, stderr=subprocess.STDOUT,
                               timeout=wall, check=False)
                time.sleep(1.0)  # let the firmware run on briefly: late panics still count
            except subprocess.TimeoutExpired:
                pass
            finally:
                emu.terminate()  # --save-state writes the flash back on exit
                try:
                    emu.wait(timeout=20)
                except subprocess.TimeoutExpired:
                    emu.kill()
                if peer is not None:
                    peer.stop()
        if peer is not None:
            print("    uart1 peer: %s, echoed %d bytes (phase %d)" % (
                "connected" if peer.connected else "NOT connected", peer.echoed, k), flush=True)
            if not peer.connected:
                peer_failures.append("the uart1 peer never connected to port %d (phase %d)" % (
                    uart1_port, k))
    log = log_path.read_text(errors="replace")
    gdb_log = gdb_path.read_text(errors="replace")
    failures = check_log(scenario, log, gdb_log) + peer_failures
    if len(phases) > 1 and gdb_log.count(END_MARK) != len(phases):
        failures.append("only %d of %d phases reached their end" % (gdb_log.count(END_MARK),
                                                                     len(phases)))
    for f in failures:
        print("FAIL: %s — %s (serial log: %s)" % (name, f, log_path), file=sys.stderr)
    if not failures:
        print("PASS: %s (%.0f s)" % (name, time.monotonic() - started))
    return not failures


def find_gdb():
    for cand in [os.environ.get("AKN_GDB"), shutil.which("xtensa-esp32s3-elf-gdb")] + \
            sorted(glob.glob("/opt/esp/tools/xtensa-esp-elf-gdb/*/xtensa-esp-elf-gdb/bin/"
                             "xtensa-esp32s3-elf-gdb")):
        if cand and os.access(cand, os.X_OK):
            return cand
    return None


def main(argv=None):
    ap = argparse.ArgumentParser(description="Run esp-emulator scenarios.")
    ap.add_argument("--image", choices=sorted(IMAGES), default="production")
    ap.add_argument("--emu", default=os.environ.get("AKN_ESP_EMU"))
    ap.add_argument("--gdb", default=None)
    ap.add_argument("--firmware", default=None)
    ap.add_argument("--elf", default=None)
    ap.add_argument("--log-dir", default=str(ROOT / "build/emu"))
    ap.add_argument("scenarios", nargs="*")
    args = ap.parse_args(argv)
    firmware, elf, default_glob = IMAGES[args.image]
    args.firmware = args.firmware or str(ROOT / firmware)
    args.elf = args.elf or str(ROOT / elf)

    args.gdb = args.gdb or find_gdb()
    problems = [msg for ok, msg in (
        (args.emu and os.access(args.emu, os.X_OK), "esp-emu not found (--emu / AKN_ESP_EMU)"),
        (args.gdb, "xtensa-esp32s3-elf-gdb not found (--gdb / AKN_GDB)"),
        (Path(args.firmware).is_file(), "no %s — build and merge-bin first" % args.firmware),
        (Path(args.elf).is_file(), "no %s — build first" % args.elf),
    ) if not ok]
    for p in problems:
        print("ERROR: " + p, file=sys.stderr)
    if problems:
        return 2

    scenarios = args.scenarios or sorted(glob.glob(str(ROOT / default_glob)))
    if not scenarios:
        print("ERROR: no scenarios", file=sys.stderr)
        return 2
    Path(args.log_dir).mkdir(parents=True, exist_ok=True)
    results = [run_scenario(s, args) for s in scenarios]
    print("Emulator scenarios: %d passed, %d failed." % (results.count(True),
                                                        results.count(False)))
    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
