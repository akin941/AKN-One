#!/usr/bin/env python3
"""Unit tests for scripts/test_emu.py's pure parts (no emulator needed)."""
import os
import re
import socket
import sys
import threading
import tomllib
import unittest
from pathlib import Path

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import test_emu as emu  # noqa: E402

GDB_OK = "AKN-EMU-END 3200\n"


class InjectLine(unittest.TestCase):
    def test_points_inside_input_core_update(self):
        n = emu.inject_line()
        lines = emu.INJECT_SOURCE.read_text().splitlines()
        # the line after the opening brace of input_core_update()
        start = next(i for i, l in enumerate(lines) if l.startswith("size_t input_core_update("))
        brace = next(i for i in range(start, len(lines)) if lines[i].strip() == "{")
        self.assertEqual(n, brace + 2)
        self.assertTrue(lines[n - 1].strip())


class GdbScript(unittest.TestCase):
    def test_press_windows_and_end(self):
        s = emu.gdb_script({"name": "t", "end_ms": 900,
                            "presses": [{"key": "OK", "at_ms": 400, "hold_ms": 60},
                                        {"key": "up", "at_ms": 500}]}, 4242)
        self.assertIn("target remote 127.0.0.1:4242", s)
        self.assertIn("break input_core.c:%d" % emu.inject_line(), s)
        self.assertIn("while now_ms < 900", s)
        self.assertIn("if now_ms >= 400 && now_ms < 460", s)
        self.assertIn("set var raw_bitmap = raw_bitmap | 16", s)  # OK = bit 4
        self.assertIn("if now_ms >= 500 && now_ms < 560", s)  # default hold 60 ms
        self.assertIn("set var raw_bitmap = raw_bitmap | 1", s)  # UP = bit 0
        self.assertIn(emu.END_MARK, s)

    def test_unknown_key_rejected(self):
        with self.assertRaises(SystemExit):
            emu.gdb_script({"name": "t", "end_ms": 1, "presses": [{"key": "MENU", "at_ms": 0}]},
                           1)


class CheckLog(unittest.TestCase):
    LOG = "boot: ui_ready in 159 ms\ndiag: heap=315352\nmenu: sel=1 \"x\"\napp: start about\n"

    def check(self, **scenario):
        scenario.setdefault("name", "t")
        scenario.setdefault("end_ms", 3200)
        return emu.check_log(scenario, scenario.pop("log", self.LOG),
                             scenario.pop("gdb", GDB_OK))

    def test_pass(self):
        self.assertEqual(self.check(expect=["boot: ui_ready", "app: start about"],
                                    heap_min=200000), [])

    def test_order_matters(self):
        self.assertTrue(self.check(expect=["app: start about", "boot: ui_ready"]))

    def test_missing_line(self):
        self.assertTrue(self.check(expect=["app: stop about"]))

    def test_expect_anywhere_ignores_order(self):
        self.assertEqual(self.check(expect=["app: start about"],
                                    expect_anywhere=["boot: ui_ready"]), [])
        self.assertTrue(self.check(expect_anywhere=["app: stop about"]))

    def test_default_forbid(self):
        self.assertTrue(self.check(log=self.LOG + "Guru Meditation Error: Core 1 panic'ed\n"))
        self.assertTrue(self.check(log=self.LOG + "ui: render failed: TIMEOUT\n"))

    def test_scenario_forbid(self):
        self.assertTrue(self.check(forbid=["menu: sel=1"]))

    def test_elf_panic_bind_lines_are_host_diagnostics(self):
        setup = ("[INFO  machine] Panic intercept: 'esp_system_abort' at 0x40381F74\n"
                 "[INFO  machine] Panic intercept: 'abort' at 0x4037FC50\n"
                 "[INFO  machine] Panic intercept: 'esp_panic_handler' at 0x421804C8\n"
                 "[INFO  host::net_user] user-net: DNS forwarder upstream [192.168.65.7:53]\n"
                 "[WARN  cli::run] Add net=192.168.4.0/24 to --net\n")
        self.assertEqual(self.check(log=setup + self.LOG, forbid=["panic", "192.168"]), [])

    def test_interleaved_host_diagnostic_rejoins_serial_line(self):
        log = ("I (149) boot: Loaded app from"
               "[INFO  machine] App akn-one d45e6ba from flash offset 0x420000: ELF\n"
               " partition at offset 0x420000\r\n"
               "boot: ui_ready in 159 ms\n")
        self.assertEqual(self.check(log=log,
                                    expect=["boot: Loaded app from partition at offset 0x420000"]), [])

    def test_runtime_panic_is_still_forbidden(self):
        hit = ("[WARN  machine] Firmware abort on hart0: 'panic_handler entered'\n"
               "Firmware abort: assert failed\n"
               "Backtrace:\n")
        self.assertTrue(self.check(log=self.LOG + hit))
        self.assertTrue(self.check(log=self.LOG + hit, forbid=["assert failed"]))
        # The bracketed host line is filtered, so a scenario's own "panic" word does not
        # reach it; the default forbidden output catches the abort instead.
        res = self.check(log=self.LOG + hit, forbid=["panic"])
        self.assertTrue(res)
        self.assertFalse(any("panic" in r for r in res))

    def test_heap_gate(self):
        self.assertTrue(self.check(heap_min=400000))
        self.assertTrue(self.check(log="boot: ui_ready\n", heap_min=1))

    def test_drops_must_be_zero(self):
        ok = self.LOG + "diag: heap=310000 min=300000 fps=1.0 drops=0 overruns=4\n"
        self.assertEqual(self.check(log=ok), [])
        bad = self.LOG + "diag: heap=310000 min=300000 fps=1.0 drops=3 overruns=0\n"
        self.assertTrue(self.check(log=bad))

    def test_heap_delta(self):
        log = ("diag: heap=300000\n" "diag: heap=310000 min=300000 fps=1.0 drops=0 overruns=0\n"
               "diag: heap=310500 min=300000 fps=1.0 drops=0 overruns=0\n")
        self.assertEqual(self.check(log=log, heap_delta_max=1024), [])  # boot line ignored
        self.assertTrue(self.check(log=log, heap_delta_max=100))
        self.assertTrue(self.check(log="diag: heap=1 min=1 fps=0.0 drops=0 overruns=0\n",
                                   heap_delta_max=1024))  # needs two lines

    def test_forbid_after(self):
        rule = [{"after": "menu: sel=1", "text": "app: start"}]
        self.assertTrue(self.check(forbid_after=rule))  # app: start follows sel=1
        rule = [{"after": "app: start about", "text": "menu: sel="}]
        self.assertEqual(self.check(forbid_after=rule), [])  # sel= only before
        rule = [{"after": "not in the log", "text": "x"}]
        self.assertTrue(self.check(forbid_after=rule))  # a missing anchor fails

    def test_schedule_must_complete(self):
        self.assertTrue(self.check(gdb="Remote connection closed\n"))


class Scenarios(unittest.TestCase):
    """Every committed scenario parses and names only known keys."""

    def test_committed_scenarios(self):
        files = sorted((emu.ROOT / "test/emu").rglob("*.toml"))  # soak/ included
        self.assertTrue(files)
        for f in files:
            s = tomllib.loads(f.read_text())
            self.assertTrue(re.match(r"^emu-[a-z0-9-]+$", s["name"]), f)
            self.assertGreater(s["end_ms"], 0, f)
            self.assertTrue(s["expect"], f)
            for p in s.get("presses", []):
                self.assertIn(p["key"].upper(), emu.KEYS, f)
                # ADR-0044: a boot before the last ends at reset_by_ms, the last at end_ms
                last = p.get("boot", 0) >= s.get("soft_resets", 0)
                limit = s["end_ms"] if last else s["reset_by_ms"]
                # a phase before a `control = reset` ends at that reset's at_ms
                resets = sorted(int(c["at_ms"]) for c in s.get("control", [])
                                if c["command"] == "reset")
                if p.get("phase", 0) < len(resets):
                    limit = resets[p.get("phase", 0)]
                self.assertLess(p["at_ms"] + p.get("hold_ms", 60), limit, f)
            emu.gdb_script(s, 1)  # generates without error
            emu.validate_uart1(s)  # a uart1 peer only where it can work
            # storage-image scenarios live in test/emu/storage/ (or soak/),
            # and nothing in storage/ runs on the production image
            image = s.get("image", "production")
            if f.parent.name in ("storage", "radio", "lf", "usb", "fwupdate"):
                self.assertEqual(image, f.parent.name, f)
            elif f.parent.name != "soak":
                self.assertEqual(image, "production", f)


class MediumTransient(unittest.TestCase):
    """ADR-0035 addendum: after boot, a test image's all-time minimum may be the flash-FAT
    medium's mount transient; int stays gated everywhere and int_min may not move again."""
    LOG = ("diag: mem boot int=208128 int_min=208056 x\n"
           "diag: mem lf-open int=207200 int_min=198816 x\n"
           "diag: mem lf-read int=207200 int_min=198816 x\n")

    def scen(self, **kw):
        s = {"name": "t", "image": "lf", "mem_min": 200000}
        s.update(kw)
        return s

    def test_without_the_key_int_min_is_gated(self):
        self.assertTrue(emu.check_memory(self.scen(), self.LOG))

    def test_with_the_key_only_boot_int_min_and_every_int(self):
        self.assertEqual(emu.check_memory(self.scen(mem_medium_transient="mount"), self.LOG), [])

    def test_a_new_low_after_the_mount_fails(self):
        log = self.LOG + "diag: mem lf-stop int=207200 int_min=198000 x\n"
        msg = " ".join(emu.check_memory(self.scen(mem_medium_transient="mount"), log))
        self.assertIn("int_min moved after the medium's mount", msg)

    def test_int_below_the_floor_still_fails(self):
        log = self.LOG + "diag: mem lf-stop int=199000 int_min=198816 x\n"
        self.assertTrue(emu.check_memory(self.scen(mem_medium_transient="mount"), log))

    def test_boot_int_min_still_gated(self):
        log = "diag: mem boot int=208128 int_min=199000 x\n"
        self.assertTrue(emu.check_memory(self.scen(mem_medium_transient="mount"), log))

    def test_not_on_the_production_image(self):
        s = self.scen(mem_medium_transient="mount")
        s["image"] = "production"
        msg = " ".join(emu.check_memory(s, self.LOG))
        self.assertIn("test images' flash-FAT medium only", msg)


class SoftResets(unittest.TestCase):
    """ADR-0044: a reset the firmware does itself restarts emulated time within a phase."""

    S = {"name": "t", "end_ms": 900, "image": "fwupdate", "soft_resets": 1,
         "reset_by_ms": 5000,
         "presses": [{"key": "OK", "at_ms": 400}, {"key": "OK", "at_ms": 400, "boot": 1}],
         "pokes": [{"at_ms": 100, "var": "emu_fw_file", "value": 1, "boot": 1}]}

    def test_boots_are_counted_by_time_going_back(self):
        s = emu.gdb_script(self.S, 1)
        self.assertIn("while ($boot < 1 && now_ms < 5000) || ($boot >= 1 && now_ms < 900)", s)
        self.assertIn("  if now_ms < $last", s)
        self.assertIn("    set $boot = $boot + 1", s)

    def test_presses_and_pokes_keep_to_their_boot(self):
        s = emu.gdb_script(self.S, 1)
        self.assertIn("if now_ms >= 400 && now_ms < 460 && $boot == 0", s)
        self.assertIn("if now_ms >= 400 && now_ms < 460 && $boot == 1", s)
        self.assertIn("if $poke0 == 0 && now_ms >= 100 && $boot == 1", s)

    def test_reset_by_is_required(self):
        bad = dict(self.S)
        del bad["reset_by_ms"]
        with self.assertRaises(SystemExit):
            emu.gdb_script(bad, 1)

    def test_boot_needs_soft_resets(self):
        with self.assertRaises(SystemExit):
            emu.gdb_script({"name": "t", "end_ms": 900,
                            "presses": [{"key": "OK", "at_ms": 1, "boot": 1}]}, 1)

    def test_without_soft_resets_nothing_changes(self):
        s = emu.gdb_script({"name": "t", "end_ms": 900,
                            "presses": [{"key": "OK", "at_ms": 400}]}, 1)
        self.assertIn("while now_ms < 900", s)
        self.assertNotIn("$boot", s)
        self.assertIn("if now_ms >= 400 && now_ms < 460\n", s + "\n")


class Pokes(unittest.TestCase):
    def test_poke_fires_once(self):
        s = emu.gdb_script({"name": "t", "end_ms": 900, "image": "storage",
                            "pokes": [{"at_ms": 400, "var": "emu_medium_present",
                                       "value": 0}]}, 1)
        self.assertIn("set $poke0 = 0", s)
        self.assertIn("if $poke0 == 0 && now_ms >= 400", s)
        self.assertIn("set var emu_medium_present = 0", s)
        self.assertIn("set $poke0 = 1", s)

    def test_pokes_need_the_storage_image(self):
        with self.assertRaises(SystemExit):
            emu.gdb_script({"name": "t", "end_ms": 900,
                            "pokes": [{"at_ms": 1, "var": "emu_medium_present", "value": 0}]}, 1)

    def test_radio_pokes_only_on_the_radio_image(self):
        ok = emu.gdb_script({"name": "t", "end_ms": 900, "image": "radio",
                             "pokes": [{"at_ms": 1, "var": "emu_wifi_scene", "value": 2}]}, 1)
        self.assertIn("set var emu_wifi_scene = 2", ok)
        with self.assertRaises(SystemExit):  # a storage fake's switch is not in the radio image
            emu.gdb_script({"name": "t", "end_ms": 900, "image": "radio",
                            "pokes": [{"at_ms": 1, "var": "emu_nfc_tag", "value": 1}]}, 1)
        # ADR-0033: the radio image carries the medium substitute, so its switches too
        ok = emu.gdb_script({"name": "t", "end_ms": 900, "image": "radio",
                             "pokes": [{"at_ms": 1, "var": "emu_medium_present", "value": 0}]}, 1)
        self.assertIn("set var emu_medium_present = 0", ok)
        self.assertEqual(emu.POKE_VARS["radio"],
                         ("emu_wifi_scene", "emu_ble_scene", "emu_wps_scene",
                          "emu_medium_present", "emu_medium_formatted"))
        with self.assertRaises(SystemExit):  # nor a radio fake's in the storage image
            emu.gdb_script({"name": "t", "end_ms": 900, "image": "storage",
                            "pokes": [{"at_ms": 1, "var": "emu_ble_scene", "value": 1}]}, 1)

    def test_lf_pokes_only_on_the_lf_image(self):
        ok = emu.gdb_script({"name": "t", "end_ms": 900, "image": "lf",
                             "pokes": [{"at_ms": 1, "var": "emu_lf_scene", "value": 1}]}, 1)
        self.assertIn("set var emu_lf_scene = 1", ok)
        ok = emu.gdb_script({"name": "t", "end_ms": 900, "image": "lf",
                             "pokes": [{"at_ms": 1, "var": "emu_mod_slot0", "value": 35}]}, 1)
        self.assertIn("set var emu_mod_slot0 = 35", ok)
        self.assertEqual(emu.POKE_VARS["lf"],
                         ("emu_lf_scene", "emu_mod_slot0", "emu_mod_slot1", "emu_mod_fault",
                          "emu_medium_present", "emu_medium_formatted"))
        with self.assertRaises(SystemExit):  # a radio fake's switch is not in the LF image
            emu.gdb_script({"name": "t", "end_ms": 900, "image": "lf",
                            "pokes": [{"at_ms": 1, "var": "emu_wifi_scene", "value": 1}]}, 1)
        with self.assertRaises(SystemExit):  # nor the LF fake's in the storage image
            emu.gdb_script({"name": "t", "end_ms": 900, "image": "storage",
                            "pokes": [{"at_ms": 1, "var": "emu_lf_scene", "value": 1}]}, 1)

    def test_unknown_variable(self):
        with self.assertRaises(SystemExit):
            emu.gdb_script({"name": "t", "end_ms": 900, "image": "storage",
                            "pokes": [{"at_ms": 1, "var": "s_core", "value": 0}]}, 1)


class Control(unittest.TestCase):
    SCEN = {"name": "t", "end_ms": 900,
            "control": [{"at_ms": 300, "command": "reset"},
                        {"at_ms": 50, "phase": 1, "command": "erase-region 0x9000 0x6000"},
                        {"at_ms": 400, "phase": 1, "command": "reset"}],
            "presses": [{"key": "OK", "at_ms": 100}, {"key": "UP", "at_ms": 100, "phase": 2}]}

    def test_split_phases(self):
        phases = emu.split_phases(self.SCEN)
        self.assertEqual([p["end_ms"] for p in phases], [300, 400, 900])
        self.assertEqual([len(p["presses"]) for p in phases], [1, 0, 1])
        self.assertEqual([len(p["control"]) for p in phases], [0, 1, 0])  # resets removed

    def test_no_reset_is_one_phase(self):
        self.assertEqual(len(emu.split_phases({"name": "t", "end_ms": 5})), 1)

    def test_reset_in_wrong_phase(self):
        with self.assertRaises(SystemExit):
            emu.split_phases({"name": "t", "end_ms": 9,
                              "control": [{"at_ms": 1, "phase": 1, "command": "reset"}]})

    def test_control_command_in_gdb(self):
        s = emu.gdb_script(emu.split_phases(self.SCEN)[1], 1, 7777)
        self.assertIn("if $ctl0 == 0 && now_ms >= 50", s)
        self.assertIn("create_connection(('127.0.0.1', 7777))", s)
        self.assertIn("b'erase-region 0x9000 0x6000\\n'", s)
        self.assertNotIn("reset", s)


class ForbidBetween(unittest.TestCase):
    RULE = {"forbid_between": [{"after": "ejected", "before": "mount requested",
                                "text": "mounted x"}]}

    def run_check(self, log):
        return emu.check_log(dict(self.RULE, name="t", end_ms=1), log, GDB_OK)

    def test_clean_window(self):
        self.assertEqual(self.run_check("ejected\nmount requested\nmounted x\n"), [])

    def test_hit_inside_window(self):
        f = self.run_check("ejected\nmounted x\nmount requested\n")
        self.assertTrue(any("between" in m for m in f), f)

    def test_missing_anchors(self):
        self.assertTrue(any("anchor not found" in m for m in self.run_check("x\n")))
        self.assertTrue(any("end not found" in m for m in self.run_check("ejected\n")))


class ExpectRe(unittest.TestCase):
    def check(self, log):
        return emu.check_log({"name": "t", "end_ms": 1, "expect": ["start"],
                              "expect_re": [r"ok frames=[1-9]"]}, log, GDB_OK)

    def test_matches_after_expect(self):
        self.assertEqual(self.check("start\nok frames=12\n"), [])

    def test_zero_or_before_expect_fails(self):
        self.assertTrue(self.check("start\nok frames=0\n"))
        self.assertTrue(self.check("ok frames=3\nstart\n"))


class EmuCommand(unittest.TestCase):
    class A:
        emu = "/emu"

    def test_elf_flag_for_ble_interception(self):
        class WithElf:
            emu = "/emu"
            elf = "/p/build/akn-one.elf"
        cmd = emu.emu_command(WithElf, {"name": "t"}, "fw", 1, 2, 60, False)
        self.assertEqual(cmd[cmd.index("--elf") + 1], "/p/build/akn-one.elf")
        self.assertNotIn("--elf", emu.emu_command(self.A, {"name": "t"}, "fw", 1, 2, 60, False))

    def test_loopback_flag(self):
        cmd = emu.emu_command(self.A, {"name": "t", "rmt_loopback": "0:2"}, "fw", 1, 2, 60, False)
        self.assertEqual(cmd[cmd.index("--rmt-loopback") + 1], "0:2")
        self.assertNotIn("--save-state", cmd)

    def test_no_loopback_and_save_state(self):
        cmd = emu.emu_command(self.A, {"name": "t"}, "fw", 1, 2, 60, True)
        self.assertNotIn("--rmt-loopback", cmd)
        self.assertIn("--save-state", cmd)

    def test_bad_loopback(self):
        with self.assertRaises(SystemExit):
            emu.emu_command(self.A, {"name": "t", "rmt_loopback": "zero"}, "fw", 1, 2, 60, False)


class Uart1(unittest.TestCase):
    """AKN-0705: the host side of esp-emu's --uart1-tcp bridge."""

    class A:
        emu = "/emu"

    def test_the_flag_names_the_port_and_is_off_by_default(self):
        cmd = emu.emu_command(self.A, {"name": "t"}, "fw", 1, 2, 60, False, 5556)
        self.assertEqual(cmd[cmd.index("--uart1-tcp") + 1], "127.0.0.1:5556")
        self.assertNotIn("--uart1-tcp", emu.emu_command(self.A, {"name": "t"}, "fw", 1, 2, 60,
                                                        False))

    def test_only_an_echo_peer_on_the_production_image(self):
        self.assertIsNone(emu.validate_uart1({"name": "t"}))
        self.assertEqual(emu.validate_uart1({"name": "t", "uart1_peer": "echo"}), "echo")
        with self.assertRaises(SystemExit):
            emu.validate_uart1({"name": "t", "uart1_peer": "talk"})
        with self.assertRaises(SystemExit):
            emu.validate_uart1({"name": "t", "uart1_peer": "echo", "image": "storage"})

    def test_the_peer_sends_back_every_byte_and_nothing_of_its_own(self):
        srv = socket.socket()
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        peer = emu.Uart1Peer(srv.getsockname()[1])
        peer.start()
        conn, _ = srv.accept()
        conn.settimeout(5)
        conn.sendall(bytes(range(256)) * 4)
        got = b""
        while len(got) < 1024:
            got += conn.recv(4096)
        self.assertEqual(got, bytes(range(256)) * 4)
        conn.settimeout(0.3)
        with self.assertRaises(socket.timeout):  # it said nothing unasked
            conn.recv(1)
        peer.stop()
        self.assertTrue(peer.connected)
        self.assertEqual(peer.echoed, 1024)
        conn.close()
        srv.close()

    def test_a_peer_that_cannot_connect_says_so(self):
        srv = socket.socket()
        srv.bind(("127.0.0.1", 0))
        port = srv.getsockname()[1]
        srv.close()  # nothing listens here
        peer = emu.Uart1Peer(port, connect_s=0.3)
        peer.start()
        peer.join(timeout=5)
        self.assertFalse(peer.connected)
        self.assertEqual(peer.echoed, 0)

    def test_a_peer_stopped_while_waiting_gives_up(self):
        srv = socket.socket()
        srv.bind(("127.0.0.1", 0))
        port = srv.getsockname()[1]
        srv.close()
        peer = emu.Uart1Peer(port, connect_s=30)
        peer.start()
        threading.Event().wait(0.1)
        peer.stop()
        self.assertFalse(peer.is_alive())
        self.assertFalse(peer.connected)

    def test_the_peer_ends_when_the_emulator_closes_the_bridge(self):
        srv = socket.socket()
        srv.bind(("127.0.0.1", 0))
        srv.listen(1)
        peer = emu.Uart1Peer(srv.getsockname()[1])
        peer.start()
        conn, _ = srv.accept()
        conn.close()
        peer.join(timeout=5)
        self.assertFalse(peer.is_alive())
        self.assertTrue(peer.connected)
        srv.close()


class Images(unittest.TestCase):
    def test_mismatch(self):
        self.assertIsNone(emu.image_mismatch({}, "production"))
        self.assertIsNone(emu.image_mismatch({"image": "storage"}, "storage"))
        self.assertIn("needs the storage image",
                      emu.image_mismatch({"image": "storage"}, "production"))
        self.assertIn("needs the production image", emu.image_mismatch({}, "storage"))
        self.assertIn("unknown image", emu.image_mismatch({"image": "sd"}, "production"))

    def test_default_sets_are_disjoint(self):
        self.assertEqual(emu.IMAGES["production"][2], "test/emu/*.toml")
        self.assertEqual(emu.IMAGES["storage"][2], "test/emu/storage/*.toml")


class Memory(unittest.TestCase):
    """mem_min / mem_points / stable_re (ADR-0031)."""
    LOG = ("diag: mem boot int=211000 int_min=210900 int_big=1 dma=1 dma_big=1 psram=0\n"
           "diag: mem wifi-stop int=205000 int_min=204000 int_big=1 dma=1 dma_big=1 psram=9\n"
           "diag: mem wifi-stop int=205100 int_min=204000 int_big=1 dma=1 dma_big=1 psram=9\n")

    def test_floor_passes(self):
        self.assertEqual(emu.check_memory({"mem_min": 200000}, self.LOG), [])

    def test_floor_counts_int_min_not_psram(self):
        f = emu.check_memory({"mem_min": 204500}, self.LOG)
        self.assertTrue(f and "int_min=204000" in f[0])

    def test_floor_needs_lines(self):
        self.assertTrue(emu.check_memory({"mem_min": 1}, "boot\n"))

    def test_points(self):
        self.assertEqual(emu.check_memory({"mem_points": ["boot", "wifi-stop"]}, self.LOG), [])
        self.assertIn("wifi-open", emu.check_memory({"mem_points": ["wifi-open"]}, self.LOG)[0])

    def test_stable(self):
        rule = {"re": r"diag: mem wifi-stop int=(\d+)", "min_count": 2, "max_spread": 100}
        self.assertEqual(emu.check_memory({"stable_re": [rule]}, self.LOG), [])
        tight = dict(rule, max_spread=50)
        self.assertIn("spread 100", emu.check_memory({"stable_re": [tight]}, self.LOG)[0])
        many = dict(rule, min_count=3)
        self.assertIn("matched 2 times", emu.check_memory({"stable_re": [many]}, self.LOG)[0])


if __name__ == "__main__":
    unittest.main()
