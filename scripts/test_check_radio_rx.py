"""Unit tests for scripts/check_radio_rx.py (STARK-1009). Run: python3 -m unittest -s scripts."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_radio_rx as crx  # noqa: E402

WIFI_OK = """
static void up(void)
{
    (void)esp_wifi_init(&cfg);
    (void)esp_wifi_set_mode(WIFI_MODE_NULL); /* no station */
    (void)esp_wifi_start();
    (void)esp_wifi_set_promiscuous(true);
}
"""
BLE_OK = """
static void scan(void)
{
    params.passive = 1; /* never send a scan request */
    (void)ble_gap_disc(0, 0, &params, cb, NULL);
}
"""


class Tree:
    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.put("components/stark_wifi_transport/wifi_transport.c", WIFI_OK)
        self.put("components/stark_ble_transport/ble_transport.c", BLE_OK)

    def put(self, rel, text):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)

    def findings(self):
        return crx.check(self.root)


class CheckRadioRx(unittest.TestCase):
    def setUp(self):
        self.t = Tree()

    def tearDown(self):
        self.t.tmp.cleanup()

    def test_receive_only_tree_passes(self):
        self.assertEqual(self.t.findings(), [])

    def test_real_tree_passes(self):
        root = Path(__file__).resolve().parent.parent
        self.assertEqual(crx.check(root), [])

    def test_raw_80211_tx_refused(self):
        self.t.put("components/stark_wifi_transport/extra.c",
                   "void f(void) { esp_wifi_80211_tx(WIFI_IF_STA, b, n, false); }\n")
        self.assertTrue(any("esp_wifi_80211_tx" in f for f in self.t.findings()))

    def test_ble_advertising_refused(self):
        self.t.put("components/stark_ble_transport/adv.c",
                   "void f(void) { ble_gap_adv_start(0, NULL, 0, &p, cb, NULL); }\n")
        self.assertTrue(any("ble_gap_adv_start" in f for f in self.t.findings()))

    def test_unlisted_radio_call_refused(self):
        self.t.put("components/stark_wifi_transport/x.c",
                   "void f(void) { esp_wifi_set_max_tx_power(80); }\n")
        self.assertTrue(any("not on the receive-only list" in f for f in self.t.findings()))

    def test_allowed_call_outside_its_transport_refused(self):
        self.t.put("apps/app_wifi/app.c", "void f(void) { esp_wifi_set_channel(6, 0); }\n")
        self.assertTrue(any("outside components/stark_wifi_transport" in f
                            for f in self.t.findings()))

    def test_station_mode_refused(self):
        self.t.put("components/stark_wifi_transport/wifi_transport.c",
                   WIFI_OK.replace("WIFI_MODE_NULL", "WIFI_MODE_STA"))
        found = self.t.findings()
        self.assertTrue(any("WIFI_MODE_STA" in f for f in found))
        self.assertTrue(any("WIFI_MODE_NULL only" in f for f in found))

    def test_active_ble_scan_refused(self):
        self.t.put("components/stark_ble_transport/ble_transport.c",
                   BLE_OK.replace("passive = 1", "passive = 0"))
        found = self.t.findings()
        self.assertTrue(any("not passive" in f for f in found))
        self.assertTrue(any("active discovery" in f for f in found))

    def test_send_verbs_with_deauth_or_beacon_refused(self):
        for ident in ("send_deauth", "wifi_beacon_spam", "deauth_flood", "tx_beacon",
                      "probe_inject", "ble_jammer"):
            with self.subTest(ident=ident):
                t = Tree()
                t.put("apps/app_x/x.c", f"void {ident}(void) {{ }}\n")
                self.assertTrue(any(ident in f for f in t.findings()), ident)
                t.tmp.cleanup()

    def test_dissector_constants_and_comments_are_not_findings(self):
        self.t.put("components/stark_wifi/include/dot11_frame.h",
                   "#define DOT11_MGMT_DEAUTH 12u\n#define DOT11_MGMT_DISASSOC 10u\n"
                   "/* no deauth, no esp_wifi_80211_tx(), no ble_gap_adv_start() */\n"
                   "static const char *k = \"send_deauth esp_now_send(\";\n")
        self.assertEqual(self.t.findings(), [])

    def test_transport_header_send_path_refused(self):
        self.t.put("components/stark_wifi_transport/include/stark_wifi_transport.h",
                   "stark_err_t stark_wifi_transport_tx(const uint8_t *f, size_t n);\n")
        self.assertTrue(any("names a send path" in f for f in self.t.findings()))

    def test_missing_transport_reported(self):
        (self.t.root / "components/stark_ble_transport/ble_transport.c").unlink()
        self.assertTrue(any("ble_transport.c: missing" in f for f in self.t.findings()))

    def test_main_exit_codes(self):
        self.assertEqual(crx.main(["--root", str(self.t.root)]), 0)
        self.t.put("main/x.c", "void f(void) { esp_now_init(); }\n")
        self.assertEqual(crx.main(["--root", str(self.t.root)]), 1)


if __name__ == "__main__":
    unittest.main()
