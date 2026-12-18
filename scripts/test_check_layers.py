"""Unit tests for scripts/check_layers.py (ARCHITECTURE.md §2, §10; AKN-0016).
Run: python3 -m unittest scripts/test_check_layers.py"""
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_layers as cl  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent


class CheckLayers(unittest.TestCase):
    def test_net_toolkit_is_classified_l3(self):
        self.assertEqual(cl.layer_of("akn_net_toolkit"), 3)
        self.assertEqual(cl.check_component("akn_net_toolkit", ["akn_err"]), [])

    def test_net_toolkit_platform_ports_allowed(self):
        deps = ["esp_wifi", "esp_event", "esp_netif", "lwip", "esp_timer", "freertos"]
        self.assertEqual(cl.check_component("akn_net_toolkit", deps), [])

    def test_net_toolkit_upward_dependency_refused(self):
        errors = cl.check_component("akn_net_toolkit", ["akn_ui"])
        self.assertTrue(any("upward dependency (L3 -> L4)" in e for e in errors), errors)

    def test_net_toolkit_real_cmake_is_clean(self):
        cmake = ROOT / "components" / "akn_net_toolkit" / "CMakeLists.txt"
        deps = cl.parse_requires(cmake.read_text())
        self.assertIsNotNone(deps)
        self.assertEqual(cl.check_component("akn_net_toolkit", deps), [])

    def test_webui_is_classified_l3(self):
        self.assertEqual(cl.layer_of("akn_webui"), 3)
        deps = ["akn_board", "akn_log", "esp_wifi", "lwip", "freertos", "nvs_flash"]
        self.assertEqual(cl.check_component("akn_webui", deps), [])
        cmake = ROOT / "components" / "akn_webui" / "CMakeLists.txt"
        deps = cl.parse_requires(cmake.read_text())
        self.assertIsNotNone(deps)
        self.assertEqual(cl.check_component("akn_webui", deps), [])

    def test_cli_and_records_are_classified_l3(self):
        self.assertEqual(cl.layer_of("akn_cli"), 3)
        self.assertEqual(cl.layer_of("akn_records"), 3)
        deps = ["akn_err", "akn_records", "akn_storage", "akn_diag", "akn_wifi",
                "esp_driver_usb_serial_jtag", "freertos"]
        self.assertEqual(cl.check_component("akn_cli", deps), [])
        for comp in ("akn_cli", "akn_records"):
            cmake = ROOT / "components" / comp / "CMakeLists.txt"
            parsed = cl.parse_requires(cmake.read_text())
            self.assertIsNotNone(parsed)
            self.assertEqual(cl.check_component(comp, parsed), [])
        self.assertEqual(cl.check_component("akn_records", ["akn_wifi"]), [])
        errors = cl.check_component("akn_cli", ["akn_ui"])
        self.assertTrue(any("upward dependency (L3 -> L4)" in e for e in errors), errors)
        errors = cl.check_component("akn_records", ["akn_cli"])
        self.assertTrue(any("sideways L3" in e for e in errors), errors)

    def test_new_component_must_be_classified(self):
        self.assertIsNone(cl.layer_of("akn_unknown_future"))
        errors = cl.check_component("akn_unknown_future", [])
        self.assertTrue(any("unclassified component" in e for e in errors))

    def test_pure_component_still_refuses_platform(self):
        errors = cl.check_component("akn_gfx", ["esp_wifi"])
        self.assertTrue(any("pure component may not require a platform" in e for e in errors))

    def test_real_tree_passes(self):
        self.assertEqual(cl.main(["--root", str(ROOT)]), 0)


if __name__ == "__main__":
    unittest.main()
