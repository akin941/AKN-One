"""Unit tests for scripts/check_radio_policy.py (AKN-0001 AC 4). Run: python3 -m unittest scripts/test_check_radio_policy.py"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_radio_policy as crp  # noqa: E402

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
WIFI_ATTACK_OK = """
void tx(const uint8_t *f, size_t n)
{
    (void)esp_wifi_init(&cfg);
    (void)esp_wifi_80211_tx(WIFI_IF_STA, f, (int)n, true);
}
"""
WIFI_ATTACK_CORE_OK = """
#include <stdint.h>
size_t dot11_mgmt_build(void) { return 24u; }
"""


class Tree:
    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.put("components/akn_wifi_transport/wifi_transport.c", WIFI_OK)
        self.put("components/akn_ble_transport/ble_transport.c", BLE_OK)
        self.put("components/akn_wifi_attack/port/wifi_attack_port.c", WIFI_ATTACK_OK)
        self.put("components/akn_wifi_attack/dot11_mgmt.c", WIFI_ATTACK_CORE_OK)

    def put(self, rel, text):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)

    def findings(self):
        return crp.check(self.root)


class CheckRadioPolicy(unittest.TestCase):
    def setUp(self):
        self.t = Tree()

    def tearDown(self):
        self.t.tmp.cleanup()

    def test_policy_tree_passes(self):
        self.assertEqual(self.t.findings(), [])

    def test_real_tree_passes(self):
        root = Path(__file__).resolve().parent.parent
        self.assertEqual(crp.check(root), [])

    def test_raw_80211_tx_refused_in_receive_transport(self):
        self.t.put("components/akn_wifi_transport/extra.c",
                   "void f(void) { esp_wifi_80211_tx(WIFI_IF_STA, b, n, false); }\n")
        self.assertTrue(any("esp_wifi_80211_tx" in f for f in self.t.findings()))

    def test_raw_80211_tx_refused_outside_attack_port(self):
        self.t.put("apps/app_x/app.c",
                   "void f(void) { esp_wifi_80211_tx(WIFI_IF_STA, b, n, false); }\n")
        self.assertTrue(any("outside components/akn_wifi_attack" in f
                            for f in self.t.findings()))

    def test_ble_advertising_refused_in_scan_transport(self):
        self.t.put("components/akn_ble_transport/adv.c",
                   "void f(void) { ble_gap_adv_start(0, NULL, 0, &p, cb, NULL); }\n")
        self.assertTrue(any("ble_gap_adv_start" in f for f in self.t.findings()))

    def test_ble_advertising_allowed_in_ble_attack_port(self):
        self.t.put("components/akn_ble_attack/port/ble_attack_port.c",
                   "void f(void) { ble_gap_adv_start(0, NULL, 0, &p, cb, NULL); }\n")
        self.assertEqual(self.t.findings(), [])

    def test_softap_control_allowed_only_in_wifi_attack_port(self):
        self.t.put("components/akn_wifi_attack/port/wifi_ap_port.c",
                   "void ap(void) { esp_wifi_set_config(WIFI_IF_AP, &wc); "
                   "esp_wifi_ap_get_sta_list(&list); }\n")
        self.assertEqual(self.t.findings(), [])
        self.t.put("components/akn_wifi_transport/x.c",
                   "void ap(void) { esp_wifi_set_config(WIFI_IF_AP, &wc); }\n")
        self.assertTrue(any("esp_wifi_set_config" in f and
                            "outside components/akn_wifi_attack" in f for f in self.t.findings()))
        self.t.put("components/akn_wifi_attack/portal_ctrl.c",
                   "void ap(void) { esp_wifi_ap_get_sta_list(&list); }\n")
        self.assertTrue(any("esp_wifi_ap_get_sta_list" in f and
                            "pure attack core" in f for f in self.t.findings()))

    def test_ble_adv_data_and_identity_calls_allowed_only_in_ble_attack_port(self):
        self.t.put("components/akn_ble_attack/port/ble_attack_port.c",
                   "void f(void) { ble_gap_adv_set_data(b, 3); ble_hs_id_infer_auto(0, &t); }\n")
        self.assertEqual(self.t.findings(), [])
        self.t.put("components/akn_ble/ble_policy.c",
                   "void g(void) { ble_hs_id_infer_auto(0, &t); }\n")
        self.assertTrue(any("ble_hs_id_infer_auto" in f and "outside components/akn_ble_attack" in f
                            for f in self.t.findings()))

    def test_ble_adv_set_fields_refused_in_scan_transport(self):
        self.t.put("components/akn_ble_transport/x.c",
                   "void f(void) { ble_gap_adv_set_fields(&fields); }\n")
        self.assertTrue(any("ble_gap_adv_set_fields" in f for f in self.t.findings()))

    def test_gatt_client_port_calls_allowed_only_in_gatt_port(self):
        self.t.put("components/akn_ble_gatt/port/ble_gatt_port.c",
                   "void f(void) { ble_gap_connect(0, &a, 0, &p, cb, NULL); "
                   "ble_gap_terminate(1, 0x13); ble_gap_conn_cancel(); "
                   "ble_gap_disc(0, 0, &d, cb, NULL); ble_gap_disc_cancel(); "
                   "ble_gattc_disc_all_svcs(1, cb, NULL); "
                   "ble_gattc_disc_all_chrs(1, 0, 1, cb, NULL); "
                   "ble_gattc_read(1, 2, cb, NULL); "
                   "ble_hs_mbuf_to_flat(m, b, 16, &n); }\n")
        self.assertEqual(self.t.findings(), [])
        self.t.put("components/akn_ble_gatt/gatt_core.c",
                   "void g(void) { ble_gattc_read(1, 2, cb, NULL); }\n")
        found = self.t.findings()
        self.assertTrue(any("ble_gattc_read" in f and
                            "outside components/akn_ble_gatt/port" in f for f in found))
        self.t.put("components/akn_ble_attack/port/ble_attack_port.c",
                   "void h(void) { ble_gattc_read(1, 2, cb, NULL); }\n")
        self.assertTrue(any("ble_gattc_read" in f and
                            "outside components/akn_ble_gatt/port" in f
                            for f in self.t.findings()))

    def test_gatt_connect_refused_in_receive_transport_and_attack_port(self):
        self.t.put("components/akn_ble_transport/x.c",
                   "void f(void) { ble_gap_connect(0, &a, 0, &p, cb, NULL); }\n")
        self.assertTrue(any("ble_gap_connect" in f and "receive-only transport" in f
                            for f in self.t.findings()))
        self.t.put("components/akn_ble_attack/port/ble_attack_port.c",
                   "void f(void) { ble_gap_connect(0, &a, 0, &p, cb, NULL); }\n")
        self.assertTrue(any("ble_gap_connect" in f and
                            "outside components/akn_ble_gatt/port" in f
                            for f in self.t.findings()))

    def test_gatt_port_cannot_advertise(self):
        self.t.put("components/akn_ble_gatt/port/ble_gatt_port.c",
                   "void f(void) { ble_gap_adv_start(0, NULL, 0, &p, cb, NULL); }\n")
        self.assertTrue(any("ble_gap_adv_start" in f and
                            "outside components/akn_ble_attack" in f
                            for f in self.t.findings()))

    def test_unlisted_radio_call_refused(self):
        self.t.put("components/akn_wifi_transport/x.c",
                   "void f(void) { esp_wifi_set_max_tx_power(80); }\n")
        self.assertTrue(any("not on the radio policy list" in f for f in self.t.findings()))

    def test_allowed_call_outside_its_transport_refused(self):
        self.t.put("apps/app_wifi/app.c", "void f(void) { esp_wifi_set_channel(6, 0); }\n")
        self.assertTrue(any("outside components/akn_wifi_transport" in f
                            for f in self.t.findings()))

    def test_station_mode_refused(self):
        self.t.put("components/akn_wifi_transport/wifi_transport.c",
                   WIFI_OK.replace("WIFI_MODE_NULL", "WIFI_MODE_STA"))
        found = self.t.findings()
        self.assertTrue(any("WIFI_MODE_STA" in f for f in found))
        self.assertTrue(any("WIFI_MODE_NULL only" in f for f in found))

    def test_active_ble_scan_refused(self):
        self.t.put("components/akn_ble_transport/ble_transport.c",
                   BLE_OK.replace("passive = 1", "passive = 0"))
        found = self.t.findings()
        self.assertTrue(any("not passive" in f for f in found))
        self.assertTrue(any("active discovery" in f for f in found))

    def test_pure_attack_core_must_not_include_esp_headers(self):
        self.t.put("components/akn_wifi_attack/dot11_mgmt.c",
                   '#include "esp_wifi.h"\nsize_t dot11_mgmt_build(void) { return 0u; }\n')
        self.assertTrue(any("ESP-IDF header" in f for f in self.t.findings()))

    def test_pure_attack_core_must_not_call_radio(self):
        self.t.put("components/akn_wifi_attack/dot11_mgmt.c",
                   "void f(void) { esp_wifi_80211_tx(WIFI_IF_STA, b, n, true); }\n")
        self.assertTrue(any("pure attack core calls radio API" in f for f in self.t.findings()))

    def test_frame_builder_must_not_name_key_material(self):
        self.t.put("components/akn_wifi_attack/dot11_mgmt.c",
                   "uint8_t eapol_frame[64];\nsize_t dot11_mgmt_build(void) { return 0u; }\n")
        self.assertTrue(any("key material" in f for f in self.t.findings()))

    def test_comments_and_strings_are_not_findings(self):
        self.t.put("components/akn_wifi_attack/dot11_mgmt.c",
                   "/* no esp_wifi_80211_tx(), no ble_gap_adv_start() */\n"
                   "static const char *k = \"send_deauth esp_now_send(\";\n"
                   "#include <stdint.h>\nsize_t dot11_mgmt_build(void) { return 0u; }\n")
        self.assertEqual(self.t.findings(), [])

    def test_transport_header_send_path_refused(self):
        self.t.put("components/akn_wifi_transport/include/akn_wifi_transport.h",
                   "akn_err_t akn_wifi_transport_tx(const uint8_t *f, size_t n);\n")
        self.assertTrue(any("names a send path" in f for f in self.t.findings()))

    def test_missing_transport_reported(self):
        (self.t.root / "components/akn_ble_transport/ble_transport.c").unlink()
        self.assertTrue(any("ble_transport.c: missing" in f for f in self.t.findings()))

    def test_main_exit_codes(self):
        self.assertEqual(crp.main(["--root", str(self.t.root)]), 0)
        self.t.put("main/x.c", "void f(void) { esp_now_init(); }\n")
        self.assertEqual(crp.main(["--root", str(self.t.root)]), 1)


if __name__ == "__main__":
    unittest.main()
