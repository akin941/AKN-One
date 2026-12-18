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
    (void)esp_wifi_set_mode(WIFI_MODE_STA); /* unassociated station for TX (ADR-0069) */
    (void)esp_wifi_80211_tx(WIFI_IF_STA, f, (int)n, true);
}
"""
WIFI_AP_OK = """
void ap(void)
{
    (void)esp_wifi_set_mode(WIFI_MODE_AP);
}
"""
WPS_AIR_OK = """
void wps(void)
{
    (void)esp_wifi_init(&cfg);
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    (void)esp_wifi_set_mode(WIFI_MODE_STA);
    (void)esp_wifi_start();
    (void)esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);
    (void)esp_wifi_set_promiscuous_filter(&filter);
    (void)esp_wifi_set_promiscuous_rx_cb(cb);
    (void)esp_wifi_set_promiscuous(true);
    (void)esp_wifi_80211_tx(WIFI_IF_STA, f, (int)n, true);
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
}
"""
WIFI_ATTACK_CORE_OK = """
#include <stdint.h>
size_t dot11_mgmt_build(void) { return 24u; }
"""
WEBUI_OK = """
static void webui(void)
{
    (void)esp_wifi_init(&cfg);
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    (void)esp_wifi_set_mode(WIFI_MODE_AP);
    (void)esp_wifi_set_config(WIFI_IF_AP, &wc);
    (void)esp_wifi_start();
    (void)esp_wifi_ap_get_sta_list(&list);
    (void)esp_netif_init();
    (void)esp_netif_create_default_wifi_ap();
    int s = socket(AF_INET, SOCK_STREAM, 0);
    bind(s, &a, sizeof a);
    listen(s, 4);
    int c = accept(s, NULL, NULL);
    recv(c, b, n, 0);
    send(c, b, n, 0);
    setsockopt(s, SOL_SOCKET, SO_REUSEADDR, &one, sizeof one);
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
    (void)esp_netif_destroy(nif);
}
"""
CLI_OK = """
static void cli(void)
{
    usb_serial_jtag_driver_config_t cfg = USB_SERIAL_JTAG_DRIVER_CONFIG_DEFAULT();
    (void)usb_serial_jtag_driver_install(&cfg);
    int n = usb_serial_jtag_read_bytes(b, 64, 1);
    int w = usb_serial_jtag_write_bytes(b, (size_t)n, 1);
    (void)usb_serial_jtag_driver_uninstall();
    (void)w;
}
"""
NET_ATTACK_OK = """
void f(void)
{
    (void)esp_wifi_init(&cfg);
    (void)esp_wifi_set_mode(WIFI_MODE_STA); /* unassociated station for raw L2 TX */
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    (void)esp_wifi_start();
    (void)esp_wifi_set_channel(6, WIFI_SECOND_CHAN_NONE);
    (void)esp_wifi_set_promiscuous_filter(&filter);
    (void)esp_wifi_set_promiscuous_rx_cb(cb);
    (void)esp_wifi_set_promiscuous(true);
    (void)esp_wifi_80211_tx(WIFI_IF_STA, f, (int)n, true);
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
}
"""
WIFI_STA_OK = """
static void sta(void)
{
    (void)esp_wifi_init(&cfg);
    (void)esp_wifi_set_mode(WIFI_MODE_STA);
    (void)esp_wifi_set_config(WIFI_IF_STA, &wc);
    (void)esp_wifi_start();
    (void)esp_wifi_connect();
    (void)esp_wifi_disconnect();
    (void)esp_netif_init();
    (void)esp_netif_create_default_wifi_sta();
    (void)esp_ping_new_session(&c, &cb, &h);
}
"""
NODE_LINK_OK = """
static void link(void)
{
    (void)esp_wifi_init(&cfg);
    (void)esp_wifi_set_storage(WIFI_STORAGE_RAM);
    (void)esp_wifi_set_mode(WIFI_MODE_STA);
    (void)esp_wifi_start();
    (void)esp_wifi_set_channel(1, WIFI_SECOND_CHAN_NONE);
    (void)esp_now_init();
    (void)esp_now_register_recv_cb(recv_cb);
    (void)esp_now_register_send_cb(send_cb);
    (void)esp_now_add_peer(&peer);
    (void)esp_now_send(addr, frame, len);
    (void)esp_now_del_peer(addr);
    (void)esp_now_unregister_send_cb();
    (void)esp_now_unregister_recv_cb();
    (void)esp_now_deinit();
    (void)esp_wifi_stop();
    (void)esp_wifi_deinit();
}
"""


class Tree:
    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.put("components/akn_wifi_transport/wifi_transport.c", WIFI_OK)
        self.put("components/akn_ble_transport/ble_transport.c", BLE_OK)
        self.put("components/akn_wifi_attack/port/wifi_attack_port.c", WIFI_ATTACK_OK)
        self.put("components/akn_wifi_attack/port/wifi_ap_port.c", WIFI_AP_OK)
        self.put("components/akn_wifi_attack/port/wps_air_port.c", WPS_AIR_OK)
        self.put("components/akn_wifi_attack/dot11_mgmt.c", WIFI_ATTACK_CORE_OK)
        self.put("components/akn_net_toolkit/port/net_toolkit_port.c", WIFI_STA_OK)
        self.put("components/akn_net_attack/port/net_attack_port.c", NET_ATTACK_OK)
        self.put("components/akn_node_link/port/node_link_port.c", NODE_LINK_OK)
        self.put("components/akn_webui/port/webui_port.c", WEBUI_OK)
        self.put("components/akn_webui/web_http_core.c", "void core(void) {}\n")
        self.put("components/akn_cli/port/cli_port.c", CLI_OK)
        self.put("components/akn_cli/cli_core.c", "void core(void) {}\n")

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
                   "void ap(void) { (void)esp_wifi_set_mode(WIFI_MODE_AP); "
                   "esp_wifi_set_config(WIFI_IF_AP, &wc); "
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

    def test_sta_calls_allowed_only_in_net_toolkit_port(self):
        self.t.put("components/akn_net_toolkit/port/net_toolkit_port.c",
                   WIFI_STA_OK.replace("WIFI_MODE_STA", "WIFI_MODE_STA") +
                   "void f(void) { esp_wifi_scan_start(&c, true); "
                   "esp_netif_get_ip_info(n, &i); esp_ping_start(h); }\n")
        self.assertEqual(self.t.findings(), [])
        self.t.put("components/akn_wifi/x.c",
                   "void f(void) { esp_wifi_connect(); }\n")
        self.assertTrue(any("esp_wifi_connect" in f and
                            "outside components/akn_net_toolkit/port" in f
                            for f in self.t.findings()))
        self.t.put("apps/app_x/app.c",
                   "void f(void) { esp_netif_get_ip_info(n, &i); }\n")
        self.assertTrue(any("esp_netif_get_ip_info" in f and
                            "outside components/akn_net_toolkit/port" in f
                            for f in self.t.findings()))
        self.t.put("components/akn_net_toolkit/net_fmt.c",
                   "void f(void) { esp_ping_new_session(&c, &cb, &h); }\n")
        self.assertTrue(any("esp_ping_new_session" in f and
                            "pure net toolkit core" in f for f in self.t.findings()))

    def test_net_toolkit_port_must_be_station_mode(self):
        self.t.put("components/akn_net_toolkit/port/net_toolkit_port.c",
                   WIFI_STA_OK.replace("WIFI_MODE_STA", "WIFI_MODE_NULL"))
        found = self.t.findings()
        self.assertTrue(any("WIFI_MODE_STA only" in f for f in found))
        self.t.put("components/akn_net_toolkit/port/net_toolkit_port.c",
                   "void f(void) { esp_wifi_start(); }\n")
        self.assertTrue(any("esp_wifi_set_mode must be WIFI_MODE_STA only" in f
                            for f in self.t.findings()))

    def test_net_toolkit_pure_core_must_not_include_esp_or_lwip_headers(self):
        self.t.put("components/akn_net_toolkit/net_subnet.c",
                   '#include "lwip/sockets.h"\nvoid f(void) {}\n')
        self.assertTrue(any("pure net toolkit core includes an ESP-IDF/lwIP/mbedTLS header" in f
                            for f in self.t.findings()))
        self.t.put("components/akn_net_toolkit/net_http.c",
                   '#include "mbedtls/ssl.h"\nvoid f(void) {}\n')
        self.assertTrue(any("ESP-IDF/lwIP/mbedTLS header" in f for f in self.t.findings()))
        self.t.put("components/akn_net_toolkit/net_subnet.c",
                   "void f(void) { esp_wifi_connect(); }\n")
        self.assertTrue(any("pure net toolkit core calls radio API" in f
                            for f in self.t.findings()))

    def test_tls_calls_allowed_only_in_net_toolkit_port(self):
        self.t.put("components/akn_net_toolkit/port/net_toolkit_port.c",
                   WIFI_STA_OK.replace("WIFI_MODE_STA", "WIFI_MODE_STA") +
                   "void f(void) { mbedtls_ssl_handshake(NULL); psa_crypto_init(); }\n")
        self.assertEqual(self.t.findings(), [])
        self.t.put("apps/app_x/app.c",
                   "void f(void) { mbedtls_ssl_handshake(NULL); }\n")
        self.assertTrue(any("TLS call 'mbedtls_ssl_handshake'" in f and
                            "outside components/akn_net_toolkit/port" in f
                            for f in self.t.findings()))
        self.t.put("components/akn_net_toolkit/net_tls_fmt.c",
                   "void f(void) { mbedtls_x509_crt_parse_der(NULL, NULL, 0); }\n")
        self.assertTrue(any("TLS call 'mbedtls_x509_crt_parse_der'" in f
                            for f in self.t.findings()))

    def test_receive_transports_and_attack_ports_unchanged(self):
        self.t.put("components/akn_wifi_transport/wifi_transport.c",
                   WIFI_OK.replace("WIFI_MODE_NULL", "WIFI_MODE_STA"))
        found = self.t.findings()
        self.assertTrue(any("WIFI_MODE_STA" in f and "receive-only transport" in f
                            for f in found))
        self.assertTrue(any("WIFI_MODE_NULL only" in f for f in found))
        self.t.put("components/akn_wifi_transport/wifi_transport.c", WIFI_OK)
        self.t.put("components/akn_wifi_attack/port/wifi_ap_port.c",
                   "void ap(void) { (void)esp_wifi_set_mode(WIFI_MODE_AP); "
                   "esp_netif_init(); esp_netif_create_default_wifi_ap(); "
                   "esp_wifi_set_config(WIFI_IF_AP, &wc); }\n")
        self.assertEqual(self.t.findings(), [])

    def test_attack_tx_port_must_be_station_mode(self):
        self.t.put("components/akn_wifi_attack/port/wifi_attack_port.c",
                   WIFI_ATTACK_OK.replace("WIFI_MODE_STA", "WIFI_MODE_NULL"))
        found = self.t.findings()
        self.assertTrue(any("wifi_attack_port.c" in f and "WIFI_MODE_STA only" in f
                            for f in found))
        self.t.put("components/akn_wifi_attack/port/wifi_attack_port.c",
                   "void tx(const uint8_t *f, size_t n) { "
                   "(void)esp_wifi_80211_tx(WIFI_IF_STA, f, (int)n, true); }\n")
        found = self.t.findings()
        self.assertTrue(any("wifi_attack_port.c" in f and
                            "esp_wifi_set_mode must be WIFI_MODE_STA only" in f
                            for f in found))

    def test_ap_port_must_be_ap_mode(self):
        self.t.put("components/akn_wifi_attack/port/wifi_ap_port.c",
                   WIFI_AP_OK.replace("WIFI_MODE_AP", "WIFI_MODE_STA"))
        found = self.t.findings()
        self.assertTrue(any("wifi_ap_port.c" in f and "WIFI_MODE_AP only" in f
                            for f in found))
        self.t.put("components/akn_wifi_attack/port/wifi_ap_port.c",
                   WIFI_AP_OK.replace("WIFI_MODE_AP", "WIFI_MODE_NULL"))
        found = self.t.findings()
        self.assertTrue(any("wifi_ap_port.c" in f and "WIFI_MODE_AP only" in f
                            for f in found))

    def test_net_attack_port_calls_allowed_and_mode_pinned(self):
        self.assertEqual(self.t.findings(), [])
        self.t.put("components/akn_net_attack/net_arp.c",
                   "void f(void) { esp_wifi_80211_tx(WIFI_IF_STA, b, n, true); }\n")
        self.assertTrue(any("pure attack core calls radio API" in f
                            for f in self.t.findings()))
        self.t.put("components/akn_net_attack/net_l2.c",
                   '#include "esp_wifi.h"\nvoid f(void) {}\n')
        self.assertTrue(any("pure attack core includes an ESP-IDF header" in f
                            for f in self.t.findings()))
        self.t.put("components/akn_net_attack/port/net_attack_port.c",
                   NET_ATTACK_OK.replace("WIFI_MODE_STA", "WIFI_MODE_NULL"))
        self.assertTrue(any("net_attack_port.c" in f and "WIFI_MODE_STA only" in f
                            for f in self.t.findings()))
        self.t.put("components/akn_net_attack/port/net_attack_port.c",
                   "void f(void) { esp_wifi_80211_tx(WIFI_IF_STA, b, n, true); }\n")
        found = self.t.findings()
        self.assertTrue(any("net_attack_port.c" in f and
                            "esp_wifi_set_mode must be WIFI_MODE_STA only" in f
                            for f in found))
        (self.t.root / "components/akn_net_attack/port/net_attack_port.c").unlink()
        self.assertTrue(any("net_attack_port.c: missing" in f
                            for f in self.t.findings()))

    def test_unlisted_radio_call_refused(self):
        self.t.put("components/akn_wifi_transport/x.c",
                   "void f(void) { esp_wifi_set_max_tx_power(80); }\n")
        self.assertTrue(any("not on the radio policy list" in f for f in self.t.findings()))

    def test_allowed_call_outside_its_transport_refused(self):
        self.t.put("apps/app_wifi/app.c", "void f(void) { esp_wifi_set_channel(6, 0); }\n")
        self.assertTrue(any("outside components/akn_wifi_transport" in f
                            for f in self.t.findings()))

    def test_node_link_calls_allowed_only_in_node_link_port(self):
        self.assertEqual(self.t.findings(), [])
        self.t.put("apps/app_node/node.c", "void f(void) { (void)esp_now_send(a, b, c); }\n")
        self.assertTrue(any("node link call 'esp_now_send' outside "
                            "components/akn_node_link/port" in f for f in self.t.findings()))

    def test_node_link_port_must_be_station_mode(self):
        self.t.put("components/akn_node_link/port/node_link_port.c",
                   "void f(void) { (void)esp_wifi_set_mode(WIFI_MODE_AP); }\n")
        self.assertTrue(any("node_link_port.c: esp_wifi_set_mode must be WIFI_MODE_STA only" in f
                            for f in self.t.findings()))

    def test_node_link_pure_core_must_not_include_esp_headers_or_call_radio(self):
        self.t.put("components/akn_node_link/core_bad.c",
                   '#include "esp_now.h"\nvoid f(void) { (void)esp_wifi_start(); }\n')
        findings = self.t.findings()
        self.assertTrue(any("pure node link core includes an ESP-IDF header" in f
                            for f in findings))
        self.assertTrue(any("pure node link core calls radio API" in f for f in findings))

    def test_node_link_port_cannot_call_raw_80211_tx(self):
        self.t.put("components/akn_node_link/port/node_link_port.c",
                   NODE_LINK_OK + "\nvoid tx(void) { (void)esp_wifi_80211_tx(WIFI_IF_STA, f, n, "
                   "true); }\n")
        self.assertTrue(any("esp_wifi_80211_tx" in f for f in self.t.findings()))

    def test_station_mode_refused(self):
        self.t.put("components/akn_wifi_transport/wifi_transport.c",
                   WIFI_OK.replace("WIFI_MODE_NULL", "WIFI_MODE_STA"))
        found = self.t.findings()
        self.assertTrue(any("WIFI_MODE_STA" in f for f in found))
        self.assertTrue(any("WIFI_MODE_NULL only" in f for f in found))

    def test_wps_air_port_allowed_calls_and_mode_pinned(self):
        self.assertEqual(self.t.findings(), [])
        self.t.put("components/akn_wifi_attack/port/wps_air_port.c",
                   WPS_AIR_OK.replace("WIFI_MODE_STA", "WIFI_MODE_AP"))
        found = self.t.findings()
        self.assertTrue(any("wps_air_port.c" in f and "WIFI_MODE_STA only" in f
                            for f in found))
        (self.t.root / "components/akn_wifi_attack/port/wps_air_port.c").unlink()
        self.assertTrue(any("wps_air_port.c: missing" in f
                            for f in self.t.findings()))

    def test_wps_air_pure_core_must_not_call_any_esp_api(self):
        self.t.put("components/akn_wifi_attack/port/wps_air_port.c", WPS_AIR_OK)
        self.t.put("components/akn_wifi_attack/wps_air_sm.c",
                   "void f(void) { (void)esp_timer_get_time(); }\n")
        found = self.t.findings()
        self.assertTrue(any("wps_air_sm.c" in f and "pure attack core calls ESP API" in f
                            and "esp_timer_get_time" in f for f in found))
        self.t.put("components/akn_wifi_attack/wps_air_sm.c",
                   "void f(void) { esp_wifi_80211_tx(WIFI_IF_STA, b, n, true); }\n")
        self.assertTrue(any("pure attack core calls radio API" in f for f in self.t.findings()))
        (self.t.root / "components/akn_wifi_attack/wps_air_sm.c").unlink()
        self.assertEqual(self.t.findings(), [])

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

    def test_webui_port_calls_allowed_and_mode_pinned(self):
        self.assertEqual(self.t.findings(), [])
        self.t.put("components/akn_webui/port/webui_port.c",
                   WEBUI_OK.replace("WIFI_MODE_AP", "WIFI_MODE_STA"))
        found = self.t.findings()
        self.assertTrue(any("webui_port.c: esp_wifi_set_mode must be WIFI_MODE_AP only" in f
                            for f in found), found)
        self.t.put("components/akn_webui/port/webui_port.c",
                   WEBUI_OK.replace("WIFI_MODE_AP", "WIFI_MODE_NULL"))
        self.assertTrue(any("webui_port.c" in f and "WIFI_MODE_AP only" in f
                            for f in self.t.findings()))
        (self.t.root / "components/akn_webui/port/webui_port.c").unlink()
        self.assertTrue(any("components/akn_webui/port/webui_port.c: missing" in f
                            for f in self.t.findings()))

    def test_webui_calls_refused_outside_its_port(self):
        self.t.put("apps/app_x/app.c",
                   "void f(void) { (void)esp_netif_create_default_wifi_ap(); "
                   "(void)esp_wifi_ap_get_sta_list(&l); }\n")
        found = self.t.findings()
        self.assertTrue(any("esp_netif_create_default_wifi_ap" in f and
                            "outside components/" in f for f in found), found)
        self.assertTrue(any("esp_wifi_ap_get_sta_list" in f and
                            "outside components/" in f for f in found), found)

    def test_webui_pure_core_refuses_esp_lwip_nvs_and_socket_calls(self):
        self.t.put("components/akn_webui/web_server_core.c",
                   '#include "lwip/sockets.h"\n#include "nvs.h"\n'
                   "void f(void) { int s = socket(AF_INET, SOCK_STREAM, 0); "
                   "bind(s, &a, sizeof a); (void)esp_wifi_start(); }\n")
        found = self.t.findings()
        self.assertTrue(any("pure webui core includes an ESP-IDF/lwIP/NVS header" in f
                            for f in found), found)
        self.assertTrue(any("pure webui core calls radio API 'esp_wifi_start'" in f
                            for f in found), found)
        self.assertTrue(any("pure webui core calls socket API 'socket'" in f
                            for f in found), found)
        # Member calls through the net-ops struct are not socket calls.
        self.t.put("components/akn_webui/web_server_core.c", "void ok(void) {}\n")
        self.t.put("components/akn_webui/web_http_core.c",
                   "void f(void) { ops->accept(ops->ctx); ops->recv(ctx, fd, b, n); "
                   "ops->send(ctx, fd, b, n); }\n")
        self.assertEqual(self.t.findings(), [])

    def test_cli_usb_serial_calls_allowed_only_in_cli_port(self):
        self.assertEqual(self.t.findings(), [])
        self.t.put("apps/app_x/usb.c",
                   "void f(void) { (void)usb_serial_jtag_driver_install(&cfg); }\n")
        found = self.t.findings()
        self.assertTrue(any("usb-serial/jtag call 'usb_serial_jtag_driver_install'" in f and
                            "outside components/akn_cli/port/cli_port.c" in f
                            for f in found), found)
        self.t.put("apps/app_x/usb.c", "void ok(void) {}\n")
        self.t.put("components/akn_cli/cli_core.c",
                   "void f(void) { (void)usb_serial_jtag_read_bytes(b, 1, 1); }\n")
        found = self.t.findings()
        self.assertTrue(any("usb-serial/jtag call 'usb_serial_jtag_read_bytes'" in f and
                            "outside components/akn_cli/port/cli_port.c" in f
                            for f in found), found)
        (self.t.root / "components/akn_cli/port/cli_port.c").unlink()
        self.assertTrue(any("components/akn_cli/port/cli_port.c: missing" in f
                            for f in self.t.findings()))

    def test_cli_pure_core_refuses_esp_headers_and_radio_calls(self):
        self.t.put("components/akn_cli/cli_core.c",
                   '#include "esp_wifi.h"\nvoid f(void) { (void)esp_wifi_start(); }\n')
        found = self.t.findings()
        self.assertTrue(any("pure cli core includes an ESP-IDF header" in f for f in found),
                        found)
        self.assertTrue(any("pure cli core calls radio API 'esp_wifi_start'" in f for f in found),
                        found)
        self.t.put("components/akn_cli/cli_core.c", "void core(void) {}\n")
        self.assertEqual(self.t.findings(), [])

    def test_socket_calls_refused_outside_allowed_ports(self):
        self.t.put("apps/app_x/app.c",
                   "void f(void) { int s = socket(AF_INET, SOCK_STREAM, 0); "
                   "bind(s, &a, sizeof a); listen(s, 4); }\n")
        found = self.t.findings()
        self.assertTrue(any("socket call 'socket' outside the allowed network ports" in f
                            for f in found), found)
        self.assertTrue(any("socket call 'bind' outside the allowed network ports" in f
                            for f in found), found)
        self.assertTrue(any("socket call 'listen' outside the allowed network ports" in f
                            for f in found), found)

    def test_main_exit_codes(self):
        self.assertEqual(crp.main(["--root", str(self.t.root)]), 0)
        self.t.put("main/x.c", "void f(void) { esp_now_init(); }\n")
        self.assertEqual(crp.main(["--root", str(self.t.root)]), 1)


if __name__ == "__main__":
    unittest.main()
