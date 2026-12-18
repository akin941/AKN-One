"""Unit tests for scripts/check_node_policy.py (AKN-0029, ADR-0076).
Run: python3 -m unittest scripts/test_check_node_policy.py"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_node_policy as cnp  # noqa: E402

RADIO_OK = """
void radio(void)
{
    (void)esp_wifi_init(&cfg);
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    (void)esp_wifi_set_mode(WIFI_MODE_STA); /* unassociated station */
    (void)esp_wifi_start();
    (void)esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
    (void)esp_wifi_80211_tx(WIFI_IF_STA, f, (int)n, true);
    wifi_promiscuous_filter_t filter = {0};
    filter.filter_mask = WIFI_PROMIS_FILTER_MASK_MGMT | WIFI_PROMIS_FILTER_MASK_DATA |
                         WIFI_PROMIS_FILTER_MASK_CTRL;
    (void)esp_wifi_set_promiscuous_filter(&filter);
    (void)esp_wifi_set_promiscuous_rx_cb(promisc_rx_cb);
    (void)esp_wifi_set_promiscuous(true);
    (void)esp_wifi_set_promiscuous(false);
}
"""
PMKID_OK = """
static void capture(const uint8_t *frame, size_t len)
{
    eapol_key_t k;
    if (eapol_parse_frame(frame, len, &k) != AKN_OK) {
        return;
    }
    (void)wpa22000_format_pmkid(k.pmkid, k.ap, k.sta, NULL, 0u, line, sizeof line, &n);
    (void)wpa22000_format_eapol(k.mic, k.ap, k.sta, NULL, 0u, k.nonce, k.eapol, k.eapol_len,
                                0u, line, sizeof line, &n);
    eapol_handshake_add(&hs, &k);
}
"""
ESPNOW_OK = """
void link(void)
{
    (void)esp_now_init();
    (void)esp_now_register_recv_cb(cb);
    (void)esp_now_add_peer(&peer);
    (void)esp_now_send(addr, data, len);
}
"""
NFC_OK = """
void nfc(void)
{
    rc522_bind(&d, &io);
    (void)rc522_detect(&d, &v);
    (void)rc522_activate(&d, &found, &tag);
    (void)spi_bus_initialize(SPI2_HOST, &bus, 0);
    (void)spi_bus_add_device(SPI2_HOST, &dev, &h);
    (void)spi_device_polling_transmit(h, &t);
    (void)gpio_config(&cfg);
    (void)gpio_set_level(GPIO_NUM_3, 1);
}
"""
IR_OK = """
void ir(void)
{
    (void)ir_decode(&t, &f);
    (void)ir_encode(&f, &t, &c);
    (void)ir_tx_check(&s, 1, &p);
    (void)ir_symbols_to_timings(w, 1, &t);
    (void)ir_timings_to_symbols(&t, w, 8, &n);
    (void)rmt_new_rx_channel(&rx_cfg, &rx);
    (void)rmt_new_tx_channel(&tx_cfg, &tx);
    (void)rmt_receive(rx, buf, sizeof buf, &cfg);
    (void)rmt_transmit(tx, enc, buf, len, &cfg);
}
"""
CMAKE_OK = """
set(PURE_SRCS eapol_core.c wpa22000.c rc522.c nfc_ident.c ir_codec.c ir_nec.c ir_rc5.c ir_rc6.c ir_sirc.c ir_symbols.c ir_tx_guard.c)
if(NOT IDF_TARGET STREQUAL "esp32c3")
    message(FATAL_ERROR "esp32c3 only")
endif()
"""
PROTO_OK = """
#include <stdint.h>
size_t node_frame_encode(void) { return 0u; }
"""
BLE_OK = """
static void scan(void)
{
    struct ble_gap_disc_params params = {0};
    params.passive = 1;
    (void)ble_gap_disc(0u, 1000, &params, cb, NULL);
    (void)ble_gap_disc_cancel();
}
static void adv(void)
{
    struct ble_gap_adv_params params = {0};
    params.conn_mode = BLE_GAP_CONN_MODE_NON;
    params.disc_mode = BLE_GAP_DISC_MODE_NON;
    (void)ble_gap_adv_start(0u, NULL, 250, &params, cb, NULL);
    (void)ble_gap_adv_stop();
}
"""
SDKCONFIG_OK = """
CONFIG_BT_ENABLED=y
CONFIG_BT_NIMBLE_ENABLED=y
CONFIG_BT_NIMBLE_ROLE_CENTRAL=n
CONFIG_BT_NIMBLE_ROLE_PERIPHERAL=n
CONFIG_BT_NIMBLE_ROLE_OBSERVER=y
CONFIG_BT_NIMBLE_ROLE_BROADCASTER=y
"""


class Tree:
    def __init__(self):
        self._tmp = tempfile.TemporaryDirectory()
        self.root = Path(self._tmp.name)

    def put(self, rel, text):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text, encoding="utf-8")

    def base(self):
        self.put("node/components/akn_node/node_radio.c", RADIO_OK)
        self.put("node/components/akn_node/node_espnow.c", ESPNOW_OK)
        self.put("node/components/akn_node/node_cmd.c", "int cmd(void) { return 0; }\\n")
        self.put("node/components/akn_node/node_ble.c", BLE_OK)
        self.put("node/components/akn_node/node_pmkid.c", PMKID_OK)
        self.put("node/components/akn_node/node_nfc.c", NFC_OK)
        self.put("node/components/akn_node/node_ir.c", IR_OK)
        self.put("node/components/akn_node/include/node_pins.h", "#pragma once\n")
        self.put("node/components/akn_node/CMakeLists.txt", CMAKE_OK)
        self.put("node/sdkconfig.defaults", SDKCONFIG_OK)
        self.put("node/CMakeLists.txt", CMAKE_OK)
        self.put("components/akn_node_proto/node_proto.c", PROTO_OK)
        return self

    def findings(self):
        return cnp.check(self.root)

    def close(self):
        self._tmp.cleanup()


class NodePolicyTests(unittest.TestCase):
    def setUp(self):
        self.tree = Tree()

    def tearDown(self):
        self.tree.close()

    def test_valid_tree_passes(self):
        self.assertEqual([], self.tree.base().findings())

    def test_comments_and_strings_are_not_calls(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_cmd.c",
                      "/* esp_wifi_connect(); WIFI_MODE_AP */\\n"
                      "// esp_now_send()\\nint x(void) { return 0; }\\n")
        self.assertEqual([], self.tree.findings())

    def test_wifi_call_outside_radio_is_a_finding(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_cmd.c",
                      "void f(void) { (void)esp_wifi_80211_tx(WIFI_IF_STA, p, 1, true); }\\n")
        f = self.tree.findings()
        self.assertTrue(any("node_cmd.c" in x and "outside" in x for x in f), f)

    def test_espnow_call_outside_espnow_is_a_finding(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_radio.c", RADIO_OK + """
void g(void) { (void)esp_now_send(addr, data, len); }
""")
        f = self.tree.findings()
        self.assertTrue(any("esp_now_send" in x and "node_espnow.c" in x for x in f), f)

    def test_connect_is_forbidden_even_in_radio(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_radio.c",
                      RADIO_OK + "void g(void) { (void)esp_wifi_connect(); }\\n")
        f = self.tree.findings()
        self.assertTrue(any("esp_wifi_connect" in x for x in f), f)

    def test_non_sta_mode_is_a_finding(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_radio.c",
                      RADIO_OK.replace("WIFI_MODE_STA", "WIFI_MODE_AP"))
        f = self.tree.findings()
        self.assertTrue(any("WIFI_MODE_STA only" in x for x in f), f)
        self.assertTrue(any("WIFI_MODE_AP" in x for x in f), f)

    def test_forbidden_mode_token_anywhere(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_cmd.c",
                      "int mode = WIFI_MODE_APSTA;\\n")
        f = self.tree.findings()
        self.assertTrue(any("WIFI_MODE_APSTA" in x for x in f), f)

    def test_missing_radio_and_espnow(self):
        self.tree.base()
        (self.tree.root / "node/components/akn_node/node_radio.c").unlink()
        (self.tree.root / "node/components/akn_node/node_espnow.c").unlink()
        f = self.tree.findings()
        self.assertTrue(any("node_radio.c: missing" in x for x in f), f)
        self.assertTrue(any("node_espnow.c: missing" in x for x in f), f)

    def test_radio_without_start_or_mode(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_radio.c",
                      "void f(void) { (void)esp_wifi_init(&cfg); }\\n")
        f = self.tree.findings()
        self.assertTrue(any("WIFI_MODE_STA only" in x for x in f), f)
        self.assertTrue(any("missing esp_wifi_start" in x for x in f), f)

    def test_espnow_requires_init_and_peer(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_espnow.c",
                      "void f(void) { (void)esp_now_send(a, b, c); }\\n")
        f = self.tree.findings()
        self.assertTrue(any("missing esp_now_init" in x for x in f), f)
        self.assertTrue(any("missing esp_now_add_peer" in x for x in f), f)

    def test_net_stack_call_is_refused(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_espnow.c",
                      ESPNOW_OK + "void h(void) { (void)esp_netif_init(); }\\n")
        f = self.tree.findings()
        self.assertTrue(any("esp_netif_init" in x for x in f), f)

    def test_pure_protocol_header_and_radio_call(self):
        self.tree.base()
        self.tree.put("components/akn_node_proto/node_proto.c",
                      '#include "esp_wifi.h"\\nvoid f(void) { (void)esp_wifi_start(); }\\n')
        f = self.tree.findings()
        self.assertTrue(any("ESP-IDF header" in x for x in f), f)
        self.assertTrue(any("radio call" in x for x in f), f)

    def test_cmake_target_guard_required(self):
        self.tree.base()
        self.tree.put("node/CMakeLists.txt", "project(akn-node)\\n")
        f = self.tree.findings()
        self.assertTrue(any("IDF_TARGET=esp32c3" in x for x in f), f)


    def test_ble_call_outside_node_ble_is_a_finding(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_cmd.c",
                      "void f(void) { (void)ble_gap_adv_stop(); }\n")
        f = self.tree.findings()
        self.assertTrue(any("node_cmd.c" in x and "node_ble.c" in x for x in f), f)

    def test_ble_connect_and_gatt_are_forbidden(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_ble.c", BLE_OK + """
void bad(void)
{
    (void)ble_gap_connect(0u, &addr, 1000, NULL, cb, NULL);
    (void)ble_gattc_disc_all_svcs(0u, NULL, NULL);
}
""")
        f = self.tree.findings()
        self.assertTrue(any("ble_gap_connect" in x and "forbidden" in x for x in f), f)
        self.assertTrue(any("ble_gattc_disc_all_svcs" in x and "forbidden" in x for x in f), f)

    def test_connectable_or_discoverable_adv_mode_is_forbidden(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_ble.c",
                      BLE_OK + "int m(void) { return BLE_GAP_CONN_MODE_UND; }\n")
        f = self.tree.findings()
        self.assertTrue(any("BLE_GAP_CONN_MODE_UND" in x for x in f), f)
        self.tree.put("node/components/akn_node/node_ble.c",
                      BLE_OK + "int m(void) { return BLE_GAP_DISC_MODE_GEN; }\n")
        f = self.tree.findings()
        self.assertTrue(any("BLE_GAP_DISC_MODE_GEN" in x for x in f), f)

    def test_node_ble_requires_passive_scan_and_adv(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_ble.c",
                      "void f(void) { (void)ble_gap_disc(0u, 1, &p, cb, NULL); }\n")
        f = self.tree.findings()
        self.assertTrue(any("passive scan not enforced" in x for x in f), f)
        self.assertTrue(any("missing ble_gap_adv_start" in x for x in f), f)
        self.assertTrue(any("missing ble_gap_adv_stop" in x for x in f), f)

    def test_sdkconfig_ble_roles_are_pinned(self):
        self.tree.base()
        self.tree.put("node/sdkconfig.defaults",
                      "CONFIG_BT_ENABLED=y\nCONFIG_BT_NIMBLE_ENABLED=y\n"
                      "CONFIG_BT_NIMBLE_ROLE_OBSERVER=y\nCONFIG_BT_NIMBLE_ROLE_BROADCASTER=y\n"
                      "CONFIG_BT_NIMBLE_ROLE_CENTRAL=y\n")
        f = self.tree.findings()
        self.assertTrue(any("ROLE_CENTRAL must be n" in x for x in f), f)
        self.assertTrue(any("ROLE_PERIPHERAL must be n" in x for x in f), f)
        self.tree.put("node/sdkconfig.defaults", "CONFIG_BT_ENABLED=n\n")
        f = self.tree.findings()
        self.assertTrue(any("CONFIG_BT_ENABLED must be y" in x for x in f), f)

    def test_promiscuous_requirements_in_radio(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_radio.c",
                      RADIO_OK.replace("esp_wifi_set_promiscuous(true);",
                                       "esp_wifi_set_promiscuous(0);"))
        f = self.tree.findings()
        self.assertTrue(any("set_promiscuous(true)" in x for x in f), f)
        self.tree.put("node/components/akn_node/node_radio.c",
                      RADIO_OK.replace("WIFI_PROMIS_FILTER_MASK_CTRL", "0"))
        f = self.tree.findings()
        self.assertTrue(any("FILTER_MASK_CTRL" in x for x in f), f)
        self.tree.put("node/components/akn_node/node_radio.c",
                      RADIO_OK.replace("esp_wifi_set_promiscuous(false);", ""))
        f = self.tree.findings()
        self.assertTrue(any("set_promiscuous(false)" in x for x in f), f)

    def test_eapol_call_outside_pmkid_is_a_finding(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_cmd.c",
                      "void f(void) { (void)eapol_parse_frame(p, 1, &k); }\n")
        f = self.tree.findings()
        self.assertTrue(any("node_cmd.c" in x and "node_pmkid.c" in x for x in f), f)

    def test_pmkid_file_required(self):
        self.tree.base()
        (self.tree.root / "node/components/akn_node/node_pmkid.c").unlink()
        f = self.tree.findings()
        self.assertTrue(any("node_pmkid.c: missing" in x for x in f), f)

    def test_pmkid_forbids_deauth_tx(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_pmkid.c",
                      PMKID_OK + "void bad(void) { (void)node_radio_send_deauth(a, b, true, 1, 7); }\n")
        f = self.tree.findings()
        self.assertTrue(any("passive capture" in x and "node_radio_send_deauth" in x for x in f), f)

    def test_pmkid_requires_eapol_and_22000_calls(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_pmkid.c", "int x(void) { return 0; }\n")
        f = self.tree.findings()
        self.assertTrue(any("missing eapol_parse_frame" in x for x in f), f)
        self.assertTrue(any("missing wpa22000_format_pmkid" in x for x in f), f)
        self.assertTrue(any("missing wpa22000_format_eapol" in x for x in f), f)

    def test_node_cmake_requires_pure_eapol_sources(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/CMakeLists.txt", "set(SRCS node_cmd.c)\n")
        f = self.tree.findings()
        self.assertTrue(any("missing pure source eapol_core.c" in x for x in f), f)
        self.assertTrue(any("missing pure source wpa22000.c" in x for x in f), f)

    def test_nfc_and_ir_files_required(self):
        self.tree.base()
        (self.tree.root / "node/components/akn_node/node_nfc.c").unlink()
        (self.tree.root / "node/components/akn_node/node_ir.c").unlink()
        (self.tree.root / "node/components/akn_node/include/node_pins.h").unlink()
        f = self.tree.findings()
        self.assertTrue(any("node_nfc.c: missing" in x for x in f), f)
        self.assertTrue(any("node_ir.c: missing" in x for x in f), f)
        self.assertTrue(any("node_pins.h: missing" in x for x in f), f)

    def test_spi_call_outside_nfc_is_a_finding(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_cmd.c",
                      "void f(void) { (void)spi_bus_initialize(SPI2_HOST, &b, 0); }\n")
        f = self.tree.findings()
        self.assertTrue(any("node_cmd.c" in x and "SPI call" in x and "node_nfc.c" in x
                            for x in f), f)

    def test_rmt_call_outside_ir_is_a_finding(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_cmd.c",
                      "void f(void) { (void)rmt_transmit(tx, e, b, n, &c); }\n")
        f = self.tree.findings()
        self.assertTrue(any("node_cmd.c" in x and "RMT call" in x and "node_ir.c" in x
                            for x in f), f)

    def test_gpio_call_outside_nfc_is_a_finding(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_cmd.c",
                      "void g(void) { (void)gpio_set_level(0, 1); }\n")
        f = self.tree.findings()
        self.assertTrue(any("node_cmd.c" in x and "GPIO call" in x and "node_nfc.c" in x
                            for x in f), f)

    def test_nfc_and_ir_never_call_the_radio(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_nfc.c",
                      NFC_OK + "void bad(void) { (void)esp_wifi_start(); (void)esp_now_send(a, b, 0); }\n")
        self.tree.put("node/components/akn_node/node_ir.c",
                      IR_OK + "void bad(void) { (void)ble_gap_adv_stop(); }\n")
        f = self.tree.findings()
        self.assertTrue(any("node_nfc.c" in x and "esp_wifi_start" in x for x in f), f)
        self.assertTrue(any("node_nfc.c" in x and "esp_now_send" in x for x in f), f)
        self.assertTrue(any("node_ir.c" in x and "ble_gap_adv_stop" in x for x in f), f)

    def test_nfc_requires_pure_rc522_driver(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_nfc.c",
                      "void f(void) { (void)spi_bus_initialize(SPI2_HOST, &b, 0); }\n")
        f = self.tree.findings()
        self.assertTrue(any("missing rc522_bind" in x for x in f), f)
        self.assertTrue(any("missing rc522_detect" in x for x in f), f)
        self.assertTrue(any("missing rc522_activate" in x for x in f), f)

    def test_ir_requires_rmt_channels_and_pure_codec(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/node_ir.c", "int x(void) { return 0; }\n")
        f = self.tree.findings()
        self.assertTrue(any("missing RMT RX/TX channel setup" in x for x in f), f)
        self.assertTrue(any("missing pure IR codec call" in x for x in f), f)

    def test_node_cmake_requires_pure_nfc_ir_sources(self):
        self.tree.base()
        self.tree.put("node/components/akn_node/CMakeLists.txt",
                      "set(PURE_SRCS eapol_core.c wpa22000.c)\n"
                      'if(NOT IDF_TARGET STREQUAL "esp32c3")\n'
                      '    message(FATAL_ERROR "esp32c3 only")\n'
                      "endif()\n")
        f = self.tree.findings()
        self.assertTrue(any("missing pure source rc522.c" in x for x in f), f)
        self.assertTrue(any("missing pure source nfc_ident.c" in x for x in f), f)
        self.assertTrue(any("missing pure source ir_codec.c" in x for x in f), f)
        self.assertTrue(any("missing pure source ir_tx_guard.c" in x for x in f), f)

    def test_real_tree_passes(self):
        root = Path(__file__).resolve().parent.parent
        self.assertEqual([], cnp.check(root))


if __name__ == "__main__":
    unittest.main()
