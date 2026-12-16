"""Unit tests for tools/starkcard (STARK-1401). Run via the scripts' unittest discovery."""
import io
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent / "tools"))
import starkcard  # noqa: E402
from starkcard import ParseError  # noqa: E402
from starkcard import __main__ as cli  # noqa: E402
from starkcard import hid_script as _hs, lf as _lf  # noqa: E402

LF_OK = ("# stark-one lf read v1\n"
         "tag em4100 version=0x05 id=0x1cafbedb rate=64 frames=33\n"
         "onewire devices=2\n"
         "dev rom=28-000005f1b23c-a1 family=DS18B20 temp=25.0625 res=12\n"
         "dev rom=01-00000000e7aa-a8 family=DS1990A\n"
         "-- end --\n")
WIFI_OK = ("# stark-one wifi survey v1\n"
           "wifi channel=6 aps=1 frames=1 captures=1/1\n"
           "chan=6 frames=1 rssi=-42/-42/-42\n"
           "ap=00:11:22:33:44:55\n"
           "ch=6 t=0/8 rssi=-42 bssid=00:11:22:33:44:55 seq=256\n"
           "ble devices=0 reports=0\n"
           "-- end --\n")
HIDREC_OK = ("# stark-one hid run v1\n"
             "script name=hello.txt bytes=41 hash=0x0123abcd lines=3 keys=19\n"
             "run end=done keys=19 ms=370 line=3 stream=0xdeadbeef\n"
             "-- end --\n")
SCRIPT_OK = "# stark-hid v1\nTEXT Hello, world!\nKEY CTRL+ALT+T\nDELAY 500\nENTER\n"
IR_OK = ("# a comment\nstark-ir 1\nprotocol NEC\ncarrier 38000\n"
         "timings 9000 4500 560 0x690 560\n")
RF_OK = ("stark-subghz 1\nfreq 433920000\nmod ook\nrate 4800\nsymbols 4\n"
         "400 -1200 1200 -400\n")
NFC_OK = ("stark-nfc 1\nuid 04303B46515C67\natqa 0044\nsak 00\ntech NTAG213\n"
          "pages 2\npage 0 04303B87\npage 1 46515C67\n")


class Detect(unittest.TestCase):
    def test_each_header(self):
        self.assertEqual(starkcard.detect(LF_OK).__name__, "starkcard.lf")
        self.assertEqual(starkcard.detect(WIFI_OK).__name__, "starkcard.wifi")
        self.assertEqual(starkcard.detect(HIDREC_OK).__name__, "starkcard.hid_record")
        self.assertEqual(starkcard.detect(SCRIPT_OK).__name__, "starkcard.hid_script")
        self.assertEqual(starkcard.detect(IR_OK).__name__, "starkcard.ir")
        self.assertEqual(starkcard.detect(RF_OK).__name__, "starkcard.subghz")
        self.assertEqual(starkcard.detect(NFC_OK).__name__, "starkcard.nfc")
        self.assertIsNone(starkcard.detect("nothing\n"))
        self.assertIsNone(starkcard.detect(""))

    def test_unrecognised_raises(self):
        with self.assertRaises(ParseError):
            starkcard.parse("not a stark file\n")


class Lf(unittest.TestCase):
    def test_example(self):
        r = starkcard.parse(LF_OK)
        self.assertEqual(r["tag"], {"kind": "em4100", "version": 5, "id": 0x1cafbedb,
                                    "rate": 64, "frames": 33})
        self.assertEqual(len(r["devices"]), 2)
        self.assertEqual(r["devices"][0]["temp_c"], 25.0625)
        self.assertIsNone(r["devices"][1]["temp"])

    def test_tag_none_and_onewire_none(self):
        r = starkcard.parse("# stark-one lf read v1\ntag none\nonewire none\n-- end --\n")
        self.assertEqual(r["tag"]["kind"], "none")
        self.assertEqual(r["devices"], [])

    def test_hid_variants(self):
        r = starkcard.parse("# stark-one lf read v1\n"
                            "tag hid bits=26 facility=12 card=3456 frames=6\n"
                            "onewire none\n-- end --\n")
        self.assertEqual(r["tag"], {"kind": "hid", "bits": 26, "facility": 12, "card": 3456,
                                    "frames": 6})
        r = starkcard.parse("# stark-one lf read v1\n"
                            "tag hid bits=44 data=0x1234567890a frames=2\nonewire none\n"
                            "-- end --\n")
        self.assertEqual(r["tag"]["data"], 0x1234567890a)

    def _bad(self, text, line):
        with self.assertRaises(ParseError) as cm:
            starkcard.parse(text)
        self.assertEqual(cm.exception.line, line, cm.exception.message)

    def test_rejections(self):
        with self.assertRaises(ParseError) as cm:
            _lf.parse("tag none\n")
        self.assertEqual(cm.exception.line, 1)                            # no header
        self._bad("# stark-one lf read v1\ntag bogus\n", 2)               # bad tag
        self._bad("# stark-one lf read v1\ntag em4100 version=0x5 id=0x1 rate=64 frames=1\n", 2)
        self._bad("# stark-one lf read v1\ntag none\nonewire devices=x\n", 3)
        self._bad("# stark-one lf read v1\ntag none\nonewire devices=1\n-- end --\n", 4)  # short
        self._bad("# stark-one lf read v1\ntag none\nonewire devices=1\n"
                  "dev rom=zz-000000000000-00 family=X\n-- end --\n", 4)
        self._bad("# stark-one lf read v1\ntag none\nonewire none\n", 4)  # missing end
        self._bad("# stark-one lf read v1\ntag none\nonewire none\n-- end --\nx\n", 5)
        self._bad("# stark-one lf read v1\ntag none\nonewire none\n-- end --\n\n", 5)  # blank
        self._bad("# stark-one lf read v1\ntag none\nonewire none\ndev rom=28-%s-00 family=X\n"
                  "-- end --\n" % ("a" * 90), 4)  # the dev line is also too long


class Wifi(unittest.TestCase):
    def test_example(self):
        r = starkcard.parse(WIFI_OK)
        self.assertEqual(r["channel"], 6)
        self.assertEqual(r["aps"], ["00:11:22:33:44:55"])
        self.assertEqual(r["captures"][0]["seq"], 256)
        self.assertEqual(r["devices"], [])

    def test_ble_device_and_no_name(self):
        text = ("# stark-one wifi survey v1\nwifi channel=0 aps=0 frames=0 captures=0/0\n"
                "ble devices=2 reports=5\n"
                "dev=aa:bb:cc:dd:ee:ff type=1 rssi=-80 name=My.Watch\n"
                "dev=00:11:22:33:44:55 type=0 rssi=-60 name=-\n-- end --\n")
        r = starkcard.parse(text)
        self.assertEqual(r["devices"][0]["name"], "My.Watch")
        self.assertEqual(r["devices"][1]["name"], "-")

    def _bad(self, text, line):
        with self.assertRaises(ParseError) as cm:
            starkcard.parse(text)
        self.assertEqual(cm.exception.line, line, cm.exception.message)

    def test_rejections(self):
        self._bad("# stark-one wifi survey v1\nwifi channel=6 aps=1 frames=1 captures=1/1\n"
                  "chan=6 frames=1 rssi=-42/-42/-42\nap=00:11:22:33:44:55\n"
                  "ch=6 t=0/8 rssi=-42 bssid=00:11:22:33:44:55 seq=256\nble devices=0 reports=0\n",
                  7)  # missing -- end --
        self._bad("# stark-one wifi survey v1\nwifi channel=99 aps=0 frames=0 captures=0/0\n"
                  "ble devices=0 reports=0\n-- end --\n", 2)  # channel out of range
        self._bad("# stark-one wifi survey v1\nwifi channel=0 aps=1 frames=0 captures=0/0\n"
                  "ble devices=0 reports=0\n-- end --\n", 3)  # ap line missing, ble found instead
        self._bad("# stark-one wifi survey v1\nwifi channel=0 aps=0 frames=0 captures=0/0\n"
                  "ble devices=0 reports=0\n-- end --\nextra\n", 5)
        self._bad("# stark-one wifi survey v1\nwifi channel=0 aps=0 frames=0 captures=0/0\n"
                  "ble devices=1 reports=1\ndev=aa:bb:cc:dd:ee:ff type=0 rssi=5 name=x\n"
                  "-- end --\n", 4)  # positive rssi


class HidRecord(unittest.TestCase):
    def test_example(self):
        r = starkcard.parse(HIDREC_OK)
        self.assertEqual(r["script"]["hash"], 0x0123abcd)
        self.assertEqual(r["run"]["end"], "done")
        self.assertEqual(r["run"]["stream"], 0xdeadbeef)

    def _bad(self, text, line):
        with self.assertRaises(ParseError) as cm:
            starkcard.parse(text)
        self.assertEqual(cm.exception.line, line, cm.exception.message)

    def test_rejections(self):
        self._bad("# stark-one hid run v1\nscript name=a bytes=1 hash=0xBAD lines=1 keys=1\n", 2)
        self._bad("# stark-one hid run v1\nscript name=a bytes=1 hash=0x00000000 lines=1 keys=1\n"
                  "run end=explode keys=1 ms=1 line=1 stream=0x00000000\n-- end --\n", 3)
        self._bad("# stark-one hid run v1\nscript name=a bytes=1 hash=0x00000000 lines=1 keys=1\n"
                  "run end=done keys=1 ms=1 line=1 stream=0x00000000\n", 4)  # missing end


class HidScript(unittest.TestCase):
    def test_example(self):
        r = starkcard.parse(SCRIPT_OK)
        self.assertEqual(r["keys"], 15)  # "Hello, world!" (13) + KEY + ENTER
        self.assertEqual(r["estimate_ms"], 15 * 20 + 500)
        kinds = [s["kind"] for s in r["steps"]]
        self.assertEqual(kinds, ["text", "key", "delay", "key"])

    def _bad(self, text, line):
        with self.assertRaises(ParseError) as cm:
            starkcard.parse(text)
        self.assertEqual(cm.exception.line, line, cm.exception.message)

    def test_grammar(self):
        with self.assertRaises(ParseError) as cm:
            _hs.parse("TEXT a\n")
        self.assertEqual(cm.exception.line, 1)                 # no header
        self._bad("# stark-hid v1\nREPEAT 3\n", 2)             # no loops
        self._bad("# stark-hid v1\nTEXT\n", 2)                 # TEXT needs text
        self._bad("# stark-hid v1\nTEXT caf\xe9\n", 2)         # non-ASCII
        self._bad("# stark-hid v1\nKEY A+B\n", 2)              # two keys
        self._bad("# stark-hid v1\nKEY CTRL+F13\n", 2)         # unknown name
        self._bad("# stark-hid v1\nDELAY 0\n", 2)              # bad delay
        self._bad("# stark-hid v1\nENTER x\n", 2)              # ENTER takes no arg

    def test_limits(self):
        self._bad("# stark-hid v1\n" + "TEXT " + "a" * 256 + "\n", 2)   # line over 255
        self._bad("# stark-hid v1\n" + "#c\n" * 256 + "TEXT " + "x" * 4096, 0)  # size
        self._bad("# stark-hid v1\n" + "TAB\n" * 300, 0)               # lines and keys
        self._bad("# stark-hid v1\nDELAY 10001\n", 0)                  # one delay
        self._bad("# stark-hid v1\n" + "DELAY 10000\n" * 13, 0)        # duration


class Ir(unittest.TestCase):
    def test_example(self):
        r = starkcard.parse(IR_OK)
        self.assertEqual(r["timings"], [9000, 4500, 560, 0x690, 560])
        self.assertEqual(r["carrier"], 38000)
        self.assertEqual(r["info"]["protocol"], "NEC")

    def test_no_carrier_ok(self):
        r = starkcard.parse("stark-ir 1\ntimings 100 200\n")
        self.assertIsNone(r["carrier"])

    def _bad(self, text, line):
        with self.assertRaises(ParseError) as cm:
            starkcard.parse(text)
        self.assertEqual(cm.exception.line, line, cm.exception.message)

    def test_rejections(self):
        self._bad("stark-ir 1\ncarrier 38000\n", 0)                     # no timings
        self._bad("stark-ir 1\ntimings 0 1\n", 2)                       # timing 0
        self._bad("stark-ir 1\ntimings 70000\n", 2)                     # over 65535
        self._bad("stark-ir 1\ncarrier 10000\ntimings 1\n", 2)         # carrier low
        self._bad("timings 1\n", 0)                                      # no header
        self._bad("stark-ir 1\ntimings " + "1 " * 257 + "\n", 2)        # over 256


class Subghz(unittest.TestCase):
    def test_example(self):
        r = starkcard.parse(RF_OK)
        self.assertEqual(r["freq"], 433920000)
        self.assertEqual(r["symbols_list"], [400, -1200, 1200, -400])

    def test_comments_and_blanks(self):
        r = starkcard.parse("# c\nstark-subghz 1\nfreq 433920000\n\nmod 2fsk  # fsk\n"
                            "rate 4800\nsymbols 2\n100 -200\n# trailing\n")
        self.assertEqual(r["mod"], "2fsk")

    def _bad(self, text, line):
        with self.assertRaises(ParseError) as cm:
            starkcard.parse(text)
        self.assertEqual(cm.exception.line, line, cm.exception.message)

    def test_rejections(self):
        self._bad("stark-subghz 1\nfreq 100\n", 2)                      # freq out of band
        self._bad("stark-subghz 1\nfreq 433920000\nmod am\n", 3)       # bad mod
        self._bad("stark-subghz 1\nfreq 433920000\nmod ook\nrate 4800\nsymbols 2\n"
                  "-100 200\n", 0)                                       # first negative
        self._bad("stark-subghz 1\nfreq 433920000\nmod ook\nrate 4800\nsymbols 2\n"
                  "100 200\n", 0)                                        # not alternating
        self._bad("stark-subghz 1\nfreq 433920000\nmod ook\nrate 4800\nsymbols 2\n"
                  "100 -200 300\n", 6)                                   # more than declared
        self._bad("stark-subghz 1\nfreq 433920000\nmod ook\nrate 4800\nsymbols 3\n"
                  "100 -200\n", 0)                                       # fewer than declared
        self._bad("stark-subghz 1\nfreq 433920000\nmod ook\nrate 4800\nsymbols 1\n"
                  "0\n", 6)                                              # zero
        self._bad("stark-subghz 1\nfreq 433920000\nmod ook\nrate 04800\nsymbols 1\n"
                  "100\n", 4)                                            # leading zero


class Nfc(unittest.TestCase):
    def test_example(self):
        r = starkcard.parse(NFC_OK)
        self.assertEqual(r["tech"], "NTAG213")
        self.assertEqual(r["page_data"], ["04303B87", "46515C67"])

    def test_classic_zero_pages(self):
        r = starkcard.parse("stark-nfc 1\nuid 04303B46515C67\natqa 0004\nsak 08\n"
                            "tech CLASSIC_1K\npages 0\n")
        self.assertEqual(r["pages"], 0)

    def _bad(self, text, line):
        with self.assertRaises(ParseError) as cm:
            starkcard.parse(text)
        self.assertEqual(cm.exception.line, line, cm.exception.message)

    def test_rejections(self):
        self._bad("stark-nfc 1\nuid 04303b46515c67\n", 2)              # lower-case hex
        self._bad("stark-nfc 1\nuid 0430\n", 2)                        # wrong uid length
        self._bad("stark-nfc 1\nuid 04303B46515C67\natqa 0044\nsak 00\ntech BOGUS\n", 5)
        self._bad("stark-nfc 1\nuid 04303B46515C67\natqa 0044\nsak 00\ntech NTAG213\n"
                  "pages 2\npage 0 04303B87\npage 2 46515C67\n", 8)   # gap in numbering
        self._bad("stark-nfc 1\nuid 04303B46515C67\natqa 0044\nsak 00\ntech NTAG213\n"
                  "pages 1\npage 0 04303B87\nextra\n", 8)             # content after
        self._bad("stark-nfc 1\r\nuid 04303B46515C67\n", 1)          # a CR is rejected


class RealSeeds(unittest.TestCase):
    def test_committed_seeds(self):
        root = Path(__file__).resolve().parent.parent
        for rel in ("test/emu/radio_image/seed/stark/logs/wifi_0041.txt",):
            p = root / rel
            if p.exists():
                starkcard.parse(p.read_text())
        caps = root / "test/emu/storage_image/seed/stark/captures"
        for p in sorted(caps.glob("*.ir")) if caps.exists() else []:
            if p.name == "lab_bad.ir":
                with self.assertRaises(ParseError):
                    starkcard.parse(p.read_text())
            else:
                starkcard.parse(p.read_text())


class Cli(unittest.TestCase):
    def _write(self, d, name, text):
        p = Path(d) / name
        p.write_text(text)
        return str(p)

    def test_check_and_export(self):
        with tempfile.TemporaryDirectory() as d:
            good = self._write(d, "a.txt", LF_OK)
            bad = self._write(d, "b.txt", "# stark-one lf read v1\ntag none\n")
            out, err = io.StringIO(), io.StringIO()
            with redirect_stdout(out), redirect_stderr(err):
                self.assertEqual(cli.main(["check", good]), 0)
                self.assertEqual(cli.main(["check", good, bad]), 1)
                self.assertEqual(cli.main(["check", good + ".missing"]), 1)
            self.assertIn("OK", out.getvalue())
            self.assertIn("FAIL", err.getvalue())

    def test_export_json(self):
        import json
        with tempfile.TemporaryDirectory() as d:
            good = self._write(d, "a.txt", WIFI_OK)
            bad = self._write(d, "b.txt", "nope\n")
            out = io.StringIO()
            with redirect_stdout(out):
                rc = cli.main(["export", "--json", good, bad])
            self.assertEqual(rc, 1)
            data = json.loads(out.getvalue())
            self.assertEqual(data[0]["format"], "wifi")
            self.assertIn("error", data[1])

    def test_show(self):
        with tempfile.TemporaryDirectory() as d:
            p = self._write(d, "a.txt", HIDREC_OK)
            out = io.StringIO()
            with redirect_stdout(out):
                self.assertEqual(cli.main(["show", p]), 0)
            self.assertIn('"hid-record"', out.getvalue())


if __name__ == "__main__":
    unittest.main()
