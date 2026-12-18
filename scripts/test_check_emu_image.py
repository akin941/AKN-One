#!/usr/bin/env python3
"""Unit tests for scripts/check_emu_image.py (no build needed)."""
import copy
import os
import sys
import unittest

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import check_emu_image as chk  # noqa: E402

REPO = "/p"


def comp(d, sources=(), reqs=()):
    return {"dir": d, "sources": list(sources), "include_dirs": [d + "/include"],
            "reqs": list(reqs), "priv_reqs": []}


def desc(build_dir, medium_dir, lcd_dir, nfc_dir, mod_dir, sg_dir, lab_dir):
    return {
        "build_dir": build_dir,
        "build_components": ["akn_ui", "akn_storage_medium", "akn_nfc_transport",
                             "akn_module_transport", "akn_subghz_transport",
                             "akn_lab_transport", "esp_lcd_ili9341", "main", ""],
        "build_component_info": {
            "akn_ui": comp(REPO + "/components/akn_ui", [REPO + "/components/akn_ui/a.c"]),
            "akn_storage_medium": comp(medium_dir, [medium_dir + "/m.c"]),
            "akn_nfc_transport": comp(nfc_dir, [nfc_dir + "/t.c"]),
            "akn_module_transport": comp(mod_dir, [mod_dir + "/t.c"]),
            "akn_subghz_transport": comp(sg_dir, [sg_dir + "/t.c"]),
            "akn_lab_transport": comp(lab_dir, [lab_dir + "/t.c"]),
            "esp_lcd_ili9341": comp(lcd_dir),
            "main": comp(REPO + "/main", [build_dir + "/gen.c"]),
        },
    }


PROD = desc("/p/build", REPO + "/components/akn_storage_medium",
            REPO + "/managed_components/esp_lcd_ili9341", REPO + "/components/akn_nfc_transport",
            REPO + "/components/akn_module_transport",
            REPO + "/components/akn_subghz_transport",
            REPO + "/components/akn_lab_transport")
EMU = desc("/p/build/emu-storage", REPO + "/" + chk.SUBSTITUTE_DIRS["akn_storage_medium"],
           REPO + "/test/emu/storage_image/managed_components/esp_lcd_ili9341",
           REPO + "/" + chk.SUBSTITUTE_DIRS["akn_nfc_transport"],
           REPO + "/" + chk.SUBSTITUTE_DIRS["akn_module_transport"],
           REPO + "/" + chk.SUBSTITUTE_DIRS["akn_subghz_transport"],
           REPO + "/" + chk.SUBSTITUTE_DIRS["akn_lab_transport"])


class Components(unittest.TestCase):
    def test_nfc_transport_not_substituted(self):
        emu = copy.deepcopy(EMU)
        emu["build_component_info"]["akn_nfc_transport"] = \
            PROD["build_component_info"]["akn_nfc_transport"]
        msg = " ".join(chk.compare_components(PROD, emu, REPO))
        self.assertIn("akn_nfc_transport not substituted", msg)

    def test_module_transport_not_substituted(self):
        emu = copy.deepcopy(EMU)
        emu["build_component_info"]["akn_module_transport"] = \
            PROD["build_component_info"]["akn_module_transport"]
        msg = " ".join(chk.compare_components(PROD, emu, REPO))
        self.assertIn("akn_module_transport not substituted", msg)

    def test_subghz_transport_not_substituted(self):
        emu = copy.deepcopy(EMU)
        emu["build_component_info"]["akn_subghz_transport"] = \
            PROD["build_component_info"]["akn_subghz_transport"]
        msg = " ".join(chk.compare_components(PROD, emu, REPO))
        self.assertIn("akn_subghz_transport not substituted", msg)

    def test_lab_transport_not_substituted(self):
        emu = copy.deepcopy(EMU)
        emu["build_component_info"]["akn_lab_transport"] = \
            PROD["build_component_info"]["akn_lab_transport"]
        msg = " ".join(chk.compare_components(PROD, emu, REPO))
        self.assertIn("akn_lab_transport not substituted", msg)

    def test_exactly_five_substitutions_are_allowed(self):
        self.assertEqual(len(chk.SUBSTITUTED), 5)
        self.assertEqual(chk.MAX_SUBSTITUTIONS, 5)
        self.assertEqual(chk.compare_components(PROD, EMU, REPO), [])

    def test_a_sixth_substitution_is_refused(self):
        emu = copy.deepcopy(EMU)
        emu["build_component_info"]["akn_ui"]["dir"] = \
            REPO + "/test/emu/storage_image/components/akn_ui"
        self.assertIn("akn_ui comes from", " ".join(chk.compare_components(PROD, emu, REPO)))

    def test_a_sixth_name_in_the_list_is_refused(self):
        listed = chk.SUBSTITUTED
        try:
            chk.SUBSTITUTED = listed + ("akn_sixth_transport",)
            msg = " ".join(chk.compare_components(PROD, EMU, REPO))
        finally:
            chk.SUBSTITUTED = listed
        self.assertIn("ADR-0023 allows at most 5", msg)

    def test_medium_not_substituted(self):
        emu = copy.deepcopy(EMU)
        emu["build_component_info"]["akn_storage_medium"] = \
            PROD["build_component_info"]["akn_storage_medium"]
        self.assertIn("not substituted", " ".join(chk.compare_components(PROD, emu, REPO)))

    def test_extra_component(self):
        emu = copy.deepcopy(EMU)
        emu["build_components"].append("fake_sd")
        emu["build_component_info"]["fake_sd"] = comp("/x")
        self.assertIn("component sets differ", chk.compare_components(PROD, emu, REPO)[0])

    def test_other_component_from_elsewhere(self):
        emu = copy.deepcopy(EMU)
        emu["build_component_info"]["akn_ui"]["dir"] = "/p/test/akn_ui"
        self.assertIn("akn_ui comes from", chk.compare_components(PROD, emu, REPO)[0])

    def test_changed_sources(self):
        emu = copy.deepcopy(EMU)
        emu["build_component_info"]["akn_ui"]["sources"].append("/p/components/akn_ui/b.c")
        self.assertEqual(chk.compare_components(PROD, emu, REPO), ["akn_ui: sources differ"])


class Config(unittest.TestCase):
    def test_sdkconfig(self):
        self.assertEqual(chk.compare_sdkconfig({"A": 1}, {"A": 1}), [])
        self.assertEqual(chk.compare_sdkconfig({"A": 1}, {"A": 2, "B": 3}),
                         ["sdkconfig differs: A, B"])

    def test_partitions(self):
        prod = "# c\nnvs, data, nvs, , 24K,\nfactory, app, factory, , 4M,\n"
        self.assertEqual(chk.compare_partitions(prod, prod + "emufat, data, fat, , 1M,\n"), [])
        self.assertEqual(len(chk.compare_partitions(prod, "nvs, data, nvs, , 8K,\n")), 1)


def radio_desc(build_dir, wifi_dir, ble_dir, attack_dir, gatt_dir, nfc_dir, medium_dir,
               net_dir=None, net_attack_dir=None, node_link_dir=None, wifi_attack_dir=None):
    if net_dir is None:
        net_dir = REPO + "/components/akn_net_toolkit"
    if net_attack_dir is None:
        net_attack_dir = REPO + "/components/akn_net_attack"
    if node_link_dir is None:
        node_link_dir = REPO + "/components/akn_node_link"
    if wifi_attack_dir is None:
        wifi_attack_dir = REPO + "/components/akn_wifi_attack"
    return {
        "build_dir": build_dir,
        "build_components": ["akn_ui", "akn_wifi_transport", "akn_ble_transport",
                             "akn_ble_attack", "akn_ble_gatt", "akn_net_toolkit",
                             "akn_net_attack", "akn_node_link", "akn_wifi_attack",
                             "akn_nfc_transport", "akn_storage_medium", "main", ""],
        "build_component_info": {
            "akn_ui": comp(REPO + "/components/akn_ui", [REPO + "/components/akn_ui/a.c"]),
            "akn_wifi_transport": comp(wifi_dir, [wifi_dir + "/w.c"]),
            "akn_ble_transport": comp(ble_dir, [ble_dir + "/b.c"]),
            "akn_ble_attack": comp(attack_dir, [attack_dir + "/a.c"]),
            "akn_ble_gatt": comp(gatt_dir, [gatt_dir + "/g.c"]),
            "akn_net_toolkit": comp(net_dir, [net_dir + "/n.c"]),
            "akn_net_attack": comp(net_attack_dir, [net_attack_dir + "/r.c"]),
            "akn_node_link": comp(node_link_dir, [node_link_dir + "/n.c"]),
            "akn_wifi_attack": comp(wifi_attack_dir, [wifi_attack_dir + "/w.c"]),
            "akn_nfc_transport": comp(nfc_dir, [nfc_dir + "/t.c"]),
            "akn_storage_medium": comp(medium_dir, [medium_dir + "/m.c"]),
            "main": comp(REPO + "/main", [build_dir + "/gen.c"]),
        },
    }


RADIO = chk.contract("radio")["dirs"]
RPROD = radio_desc("/p/build", REPO + "/components/akn_wifi_transport",
                   REPO + "/components/akn_ble_transport",
                   REPO + "/components/akn_ble_attack",
                   REPO + "/components/akn_ble_gatt",
                   REPO + "/components/akn_nfc_transport",
                   REPO + "/components/akn_storage_medium")
REMU = radio_desc("/p/build/emu-radio", REPO + "/" + RADIO["akn_wifi_transport"],
                  REPO + "/" + RADIO["akn_ble_transport"],
                  REPO + "/" + RADIO["akn_ble_attack"],
                  REPO + "/" + RADIO["akn_ble_gatt"],
                  REPO + "/components/akn_nfc_transport",
                  REPO + "/test/emu/storage_image/components/akn_storage_medium",
                  REPO + "/" + RADIO["akn_net_toolkit"],
                  REPO + "/" + RADIO["akn_net_attack"],
                  REPO + "/" + RADIO["akn_node_link"],
                  REPO + "/" + RADIO["akn_wifi_attack"])


class RadioContract(unittest.TestCase):
    """ADR-0032/ADR-0033/ADR-0053/ADR-0062/ADR-0065/ADR-0071/ADR-0077/ADR-0082: the radio image has its own allowlist of exactly nine."""

    def test_exactly_the_radio_transports_attack_port_and_the_medium(self):
        self.assertEqual(chk.contract("radio")["names"],
                         ("akn_wifi_transport", "akn_ble_transport", "akn_ble_attack",
                          "akn_ble_gatt", "akn_net_toolkit", "akn_net_attack",
                          "akn_node_link", "akn_wifi_attack", "akn_storage_medium"))
        self.assertEqual(chk.compare_components(RPROD, REMU, REPO, "radio"), [])

    def test_the_medium_comes_from_the_storage_image_dir_only(self):
        self.assertEqual(chk.contract("radio")["dirs"]["akn_storage_medium"],
                         "test/emu/storage_image/components/akn_storage_medium")
        emu = copy.deepcopy(REMU)
        d = REPO + "/test/emu/radio_image/components/akn_storage_medium"
        emu["build_component_info"]["akn_storage_medium"] = comp(d, [d + "/m.c"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_storage_medium not substituted", msg)

    def test_the_medium_not_substituted(self):
        emu = copy.deepcopy(REMU)
        emu["build_component_info"]["akn_storage_medium"] = copy.deepcopy(
            RPROD["build_component_info"]["akn_storage_medium"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_storage_medium not substituted", msg)

    def test_storage_allowance_is_unchanged(self):
        self.assertEqual(len(chk.contract("storage")["names"]), 5)
        self.assertNotIn("akn_wifi_transport", chk.contract("storage")["names"])

    def test_a_storage_substitute_is_refused_in_the_radio_image(self):
        emu = copy.deepcopy(REMU)
        d = REPO + "/test/emu/storage_image/components/akn_nfc_transport"
        emu["build_component_info"]["akn_nfc_transport"] = comp(d, [d + "/t.c"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_nfc_transport comes from", msg)

    def test_radio_transport_not_substituted(self):
        emu = copy.deepcopy(REMU)
        emu["build_component_info"]["akn_ble_transport"] = copy.deepcopy(
            RPROD["build_component_info"]["akn_ble_transport"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_ble_transport not substituted", msg)

    def test_a_radio_substitute_from_the_storage_dir_is_refused(self):
        emu = copy.deepcopy(REMU)
        d = REPO + "/test/emu/storage_image/components/akn_wifi_transport"
        emu["build_component_info"]["akn_wifi_transport"] = comp(d, [d + "/w.c"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_wifi_transport not substituted", msg)

    def test_a_tenth_name_is_refused(self):
        listed = chk.RADIO_SUBSTITUTED
        try:
            chk.RADIO_SUBSTITUTED = listed + ("akn_nfc_transport",)
            msg = " ".join(chk.compare_components(RPROD, REMU, REPO, "radio"))
        finally:
            chk.RADIO_SUBSTITUTED = listed
        self.assertIn("ADR-0032/ADR-0033/ADR-0053/ADR-0062/ADR-0065/ADR-0071/ADR-0077/ADR-0082 "
                      "allows at most 9", msg)

    def test_the_wps_air_port_is_substituted(self):
        emu = copy.deepcopy(REMU)
        emu["build_component_info"]["akn_wifi_attack"] = copy.deepcopy(
            RPROD["build_component_info"]["akn_wifi_attack"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_wifi_attack not substituted", msg)

    def test_the_node_link_port_is_substituted(self):
        emu = copy.deepcopy(REMU)
        emu["build_component_info"]["akn_node_link"] = copy.deepcopy(
            RPROD["build_component_info"]["akn_node_link"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_node_link not substituted", msg)

    def test_the_net_attack_port_is_substituted(self):
        emu = copy.deepcopy(REMU)
        emu["build_component_info"]["akn_net_attack"] = copy.deepcopy(
            RPROD["build_component_info"]["akn_net_attack"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_net_attack not substituted", msg)

    def test_the_net_toolkit_port_is_substituted(self):
        emu = copy.deepcopy(REMU)
        emu["build_component_info"]["akn_net_toolkit"] = copy.deepcopy(
            RPROD["build_component_info"]["akn_net_toolkit"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_net_toolkit not substituted", msg)

    def test_the_ble_attack_port_is_substituted(self):
        emu = copy.deepcopy(REMU)
        emu["build_component_info"]["akn_ble_attack"] = copy.deepcopy(
            RPROD["build_component_info"]["akn_ble_attack"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_ble_attack not substituted", msg)

    def test_the_ble_gatt_port_is_substituted(self):
        emu = copy.deepcopy(REMU)
        emu["build_component_info"]["akn_ble_gatt"] = copy.deepcopy(
            RPROD["build_component_info"]["akn_ble_gatt"])
        msg = " ".join(chk.compare_components(RPROD, emu, REPO, "radio"))
        self.assertIn("akn_ble_gatt not substituted", msg)

    def test_storage_image_refuses_radio_substitutes(self):
        emu = copy.deepcopy(EMU)
        d = REPO + "/" + RADIO["akn_wifi_transport"]
        emu["build_components"].append("akn_wifi_transport")
        emu["build_component_info"]["akn_wifi_transport"] = comp(d, [d + "/w.c"])
        prod = copy.deepcopy(PROD)
        p = REPO + "/components/akn_wifi_transport"
        prod["build_components"].append("akn_wifi_transport")
        prod["build_component_info"]["akn_wifi_transport"] = comp(p, [p + "/w.c"])
        msg = " ".join(chk.compare_components(prod, emu, REPO, "storage"))
        self.assertIn("akn_wifi_transport comes from", msg)

    def test_allow_extra_false_still_refuses_rows(self):
        prod = "nvs, data, nvs, , 24K,\n"
        self.assertEqual(chk.compare_partitions(prod, prod, allow_extra=False), [])
        self.assertEqual(len(chk.compare_partitions(prod, prod + "x, data, fat, , 1M,\n",
                                                    allow_extra=False)), 1)

    def test_radio_partitions_add_exactly_emufat(self):
        c = chk.contract("radio")
        prod = "nvs, data, nvs, , 24K,\n"
        fat = "emufat, data, fat, , 1M,\n"

        def check(emu):
            return chk.compare_partitions(prod, emu, c["extra_partitions"], c["extra_names"])

        self.assertEqual(check(prod + fat), [])
        self.assertEqual(len(check(prod)), 1)
        self.assertEqual(len(check(prod + fat + "x, data, fat, , 1M,\n")), 1)
        self.assertEqual(len(check(prod + "x, data, fat, , 1M,\n")), 1)

    def test_storage_partitions_may_add_any_rows(self):
        self.assertIsNone(chk.contract("storage")["extra_names"])

    def test_unknown_image(self):
        with self.assertRaises(ValueError):
            chk.contract("wokwi")


def lf_desc(build_dir, lf_dir, module_dir, medium_dir, nfc_dir):
    return {
        "build_dir": build_dir,
        "build_components": ["akn_ui", "akn_lf_transport", "akn_module_transport",
                             "akn_storage_medium", "akn_nfc_transport", "main", ""],
        "build_component_info": {
            "akn_ui": comp(REPO + "/components/akn_ui", [REPO + "/components/akn_ui/a.c"]),
            "akn_lf_transport": comp(lf_dir, [lf_dir + "/l.c"]),
            "akn_module_transport": comp(module_dir, [module_dir + "/m.c"]),
            "akn_storage_medium": comp(medium_dir, [medium_dir + "/s.c"]),
            "akn_nfc_transport": comp(nfc_dir, [nfc_dir + "/t.c"]),
            "main": comp(REPO + "/main", [build_dir + "/gen.c"]),
        },
    }


LF = chk.contract("lf")["dirs"]
LPROD = lf_desc("/p/build", REPO + "/components/akn_lf_transport",
                REPO + "/components/akn_module_transport",
                REPO + "/components/akn_storage_medium",
                REPO + "/components/akn_nfc_transport")
LEMU = lf_desc("/p/build/emu-lf", REPO + "/test/emu/lf_image/components/akn_lf_transport",
               REPO + "/test/emu/storage_image/components/akn_module_transport",
               REPO + "/test/emu/storage_image/components/akn_storage_medium",
               REPO + "/components/akn_nfc_transport")


class LfContract(unittest.TestCase):
    """ADR-0035: the LF image has its own allowlist of exactly three."""

    def test_exactly_the_lf_transport_module_and_medium(self):
        self.assertEqual(chk.contract("lf")["names"],
                         ("akn_lf_transport", "akn_module_transport", "akn_storage_medium"))
        self.assertEqual(chk.compare_components(LPROD, LEMU, REPO, "lf"), [])

    def test_module_and_medium_come_from_the_storage_image_dirs(self):
        self.assertEqual(LF["akn_module_transport"],
                         "test/emu/storage_image/components/akn_module_transport")
        self.assertEqual(LF["akn_storage_medium"],
                         "test/emu/storage_image/components/akn_storage_medium")
        self.assertEqual(LF["akn_lf_transport"], "test/emu/lf_image/components/akn_lf_transport")
        emu = copy.deepcopy(LEMU)
        d = REPO + "/test/emu/lf_image/components/akn_module_transport"
        emu["build_component_info"]["akn_module_transport"] = comp(d, [d + "/m.c"])
        msg = " ".join(chk.compare_components(LPROD, emu, REPO, "lf"))
        self.assertIn("akn_module_transport not substituted", msg)

    def test_lf_transport_not_substituted(self):
        emu = copy.deepcopy(LEMU)
        emu["build_component_info"]["akn_lf_transport"] = copy.deepcopy(
            LPROD["build_component_info"]["akn_lf_transport"])
        msg = " ".join(chk.compare_components(LPROD, emu, REPO, "lf"))
        self.assertIn("akn_lf_transport not substituted", msg)

    def test_a_storage_substitute_is_refused_in_the_lf_image(self):
        emu = copy.deepcopy(LEMU)
        d = REPO + "/test/emu/storage_image/components/akn_nfc_transport"
        emu["build_component_info"]["akn_nfc_transport"] = comp(d, [d + "/t.c"])
        msg = " ".join(chk.compare_components(LPROD, emu, REPO, "lf"))
        self.assertIn("akn_nfc_transport comes from", msg)

    def test_a_fourth_name_is_refused(self):
        listed = chk.LF_SUBSTITUTED
        try:
            chk.LF_SUBSTITUTED = listed + ("akn_nfc_transport",)
            msg = " ".join(chk.compare_components(LPROD, LEMU, REPO, "lf"))
        finally:
            chk.LF_SUBSTITUTED = listed
        self.assertIn("ADR-0035 allows at most 3", msg)

    def test_other_contracts_unchanged(self):
        self.assertEqual(len(chk.contract("storage")["names"]), 5)
        self.assertEqual(len(chk.contract("radio")["names"]), 9)
        self.assertNotIn("akn_lf_transport", chk.contract("radio")["names"])
        self.assertNotIn("akn_lf_transport", chk.contract("storage")["names"])

    def test_lf_partitions_add_exactly_emufat(self):
        c = chk.contract("lf")
        prod = "nvs, data, nvs, , 24K,\n"
        fat = "emufat, data, fat, , 1M,\n"

        def check(emu):
            return chk.compare_partitions(prod, emu, c["extra_partitions"], c["extra_names"])

        self.assertEqual(check(prod + fat), [])
        self.assertEqual(len(check(prod)), 1)
        self.assertEqual(len(check(prod + fat + "x, data, fat, , 1M,\n")), 1)


def usb_desc(build_dir, usb_dir, medium_dir, lf_dir, msc_dir):
    tusb = build_dir.rsplit("/build", 1)[0] + "/managed_components/espressif__esp_tinyusb"
    return {
        "build_dir": build_dir,
        "build_components": ["akn_ui", "akn_usb_transport", "akn_storage_medium",
                             "akn_usb_msc", "akn_lf_transport", "espressif__esp_tinyusb",
                             "main", ""],
        "build_component_info": {
            "akn_ui": comp(REPO + "/components/akn_ui", [REPO + "/components/akn_ui/a.c"]),
            "akn_usb_transport": comp(usb_dir, [usb_dir + "/u.c"]),
            "akn_storage_medium": comp(medium_dir, [medium_dir + "/s.c"]),
            "akn_usb_msc": comp(msc_dir, [msc_dir + "/m.c"]),
            "akn_lf_transport": comp(lf_dir, [lf_dir + "/l.c"]),
            "espressif__esp_tinyusb": comp(tusb, [tusb + "/tinyusb.c"]),
            "main": comp(REPO + "/main", [build_dir + "/gen.c"]),
        },
    }


USB = chk.contract("usb")["dirs"]
UPROD = usb_desc("/p/build", REPO + "/components/akn_usb_transport",
                 REPO + "/components/akn_storage_medium", REPO + "/components/akn_lf_transport",
                 REPO + "/components/akn_usb_msc")
UEMU = usb_desc("/p/test/emu/usb_image/build",
                REPO + "/test/emu/usb_image/components/akn_usb_transport",
                REPO + "/test/emu/storage_image/components/akn_storage_medium",
                REPO + "/components/akn_lf_transport",
                REPO + "/test/emu/usb_image/components/akn_usb_msc")


class UsbContract(unittest.TestCase):
    """ADR-0037/ADR-0051: the USB image has its own allowlist of exactly three."""

    def test_exactly_the_usb_transport_medium_and_msc(self):
        self.assertEqual(chk.contract("usb")["names"],
                         ("akn_usb_transport", "akn_storage_medium", "akn_usb_msc"))
        self.assertEqual(chk.compare_components(UPROD, UEMU, REPO, "usb"), [])

    def test_medium_comes_from_the_storage_image_dir(self):
        self.assertEqual(USB["akn_storage_medium"],
                         "test/emu/storage_image/components/akn_storage_medium")
        self.assertEqual(USB["akn_usb_transport"],
                         "test/emu/usb_image/components/akn_usb_transport")
        self.assertEqual(USB["akn_usb_msc"],
                         "test/emu/usb_image/components/akn_usb_msc")

    def test_msc_not_substituted(self):
        emu = copy.deepcopy(UEMU)
        emu["build_component_info"]["akn_usb_msc"] = copy.deepcopy(
            UPROD["build_component_info"]["akn_usb_msc"])
        msg = " ".join(chk.compare_components(UPROD, emu, REPO, "usb"))
        self.assertIn("akn_usb_msc not substituted", msg)

    def test_usb_transport_not_substituted(self):
        emu = copy.deepcopy(UEMU)
        emu["build_component_info"]["akn_usb_transport"] = copy.deepcopy(
            UPROD["build_component_info"]["akn_usb_transport"])
        msg = " ".join(chk.compare_components(UPROD, emu, REPO, "usb"))
        self.assertIn("akn_usb_transport not substituted", msg)

    def test_the_stack_must_be_in_both(self):
        emu = copy.deepcopy(UEMU)
        emu["build_components"].remove("espressif__esp_tinyusb")
        del emu["build_component_info"]["espressif__esp_tinyusb"]
        msg = " ".join(chk.compare_components(UPROD, emu, REPO, "usb"))
        self.assertIn("component sets differ", msg)

    def test_an_lf_substitute_is_refused_in_the_usb_image(self):
        emu = copy.deepcopy(UEMU)
        d = REPO + "/test/emu/lf_image/components/akn_lf_transport"
        emu["build_component_info"]["akn_lf_transport"] = comp(d, [d + "/l.c"])
        msg = " ".join(chk.compare_components(UPROD, emu, REPO, "usb"))
        self.assertIn("akn_lf_transport comes from", msg)

    def test_a_fourth_name_is_refused(self):
        listed = chk.USB_SUBSTITUTED
        try:
            chk.USB_SUBSTITUTED = listed + ("akn_lf_transport",)
            msg = " ".join(chk.compare_components(UPROD, UEMU, REPO, "usb"))
        finally:
            chk.USB_SUBSTITUTED = listed
        self.assertIn("ADR-0037/ADR-0051 allows at most 3", msg)

    def test_other_contracts_unchanged(self):
        self.assertEqual(len(chk.contract("storage")["names"]), 5)
        self.assertEqual(len(chk.contract("radio")["names"]), 9)
        self.assertEqual(len(chk.contract("lf")["names"]), 3)
        for image in ("storage", "radio", "lf"):
            self.assertNotIn("akn_usb_transport", chk.contract(image)["names"])
            self.assertNotIn("akn_usb_msc", chk.contract(image)["names"])

    def test_usb_partitions_add_exactly_emufat(self):
        c = chk.contract("usb")
        prod = "nvs, data, nvs, , 24K,\n"
        fat = "emufat, data, fat, , 1M,\n"

        def check(emu):
            return chk.compare_partitions(prod, emu, c["extra_partitions"], c["extra_names"])

        self.assertEqual(check(prod + fat), [])
        self.assertEqual(len(check(prod)), 1)
        self.assertEqual(len(check(prod + fat + "x, data, fat, , 1M,\n")), 1)



def fw_desc(build_dir, msc_dir, usb_dir):
    return {
        "build_dir": build_dir,
        "build_components": ["akn_ui", "akn_usb_msc", "akn_usb_transport", "main", ""],
        "build_component_info": {
            "akn_ui": comp(REPO + "/components/akn_ui", [REPO + "/components/akn_ui/a.c"]),
            "akn_usb_msc": comp(msc_dir, [msc_dir + "/m.c"]),
            "akn_usb_transport": comp(usb_dir, [usb_dir + "/u.c"]),
            "main": comp(REPO + "/main", [build_dir + "/gen.c"]),
        },
    }


FPROD = fw_desc("/p/build", REPO + "/components/akn_usb_msc",
                REPO + "/components/akn_usb_transport")
FEMU = fw_desc("/p/test/emu/fwupdate_image/build",
               REPO + "/test/emu/fwupdate_image/components/akn_usb_msc",
               REPO + "/components/akn_usb_transport")


class FwupdateContract(unittest.TestCase):
    """ADR-0044: the fwupdate image substitutes the staging volume's MSC component, nothing else,
    and keeps production's partition table exactly."""

    def test_exactly_the_msc_component(self):
        self.assertEqual(chk.contract("fwupdate")["names"], ("akn_usb_msc",))
        self.assertEqual(chk.contract("fwupdate")["dirs"]["akn_usb_msc"],
                         "test/emu/fwupdate_image/components/akn_usb_msc")
        self.assertEqual(chk.compare_components(FPROD, FEMU, REPO, "fwupdate"), [])

    def test_msc_not_substituted(self):
        emu = copy.deepcopy(FEMU)
        emu["build_component_info"]["akn_usb_msc"] = copy.deepcopy(
            FPROD["build_component_info"]["akn_usb_msc"])
        msg = " ".join(chk.compare_components(FPROD, emu, REPO, "fwupdate"))
        self.assertIn("akn_usb_msc not substituted", msg)

    def test_the_usb_transport_stays_production(self):
        emu = copy.deepcopy(FEMU)
        d = REPO + "/test/emu/usb_image/components/akn_usb_transport"
        emu["build_component_info"]["akn_usb_transport"] = comp(d, [d + "/u.c"])
        msg = " ".join(chk.compare_components(FPROD, emu, REPO, "fwupdate"))
        self.assertIn("akn_usb_transport comes from", msg)

    def test_a_second_name_is_refused(self):
        listed = chk.FWUPDATE_SUBSTITUTED
        try:
            chk.FWUPDATE_SUBSTITUTED = listed + ("akn_usb_transport",)
            msg = " ".join(chk.compare_components(FPROD, FEMU, REPO, "fwupdate"))
        finally:
            chk.FWUPDATE_SUBSTITUTED = listed
        self.assertIn("ADR-0044 allows at most 1", msg)

    def test_partitions_are_production_exactly(self):
        c = chk.contract("fwupdate")
        prod = "nvs, data, nvs, , 24K,\nota_0, app, ota_0, , 4M,\n"

        def check(emu):
            return chk.compare_partitions(prod, emu, c["extra_partitions"], c["extra_names"])

        self.assertEqual(check(prod), [])
        self.assertEqual(len(check(prod + "emufat, data, fat, , 1M,\n")), 1)
        self.assertEqual(len(check("nvs, data, nvs, , 24K,\n")), 1)

    def test_other_contracts_unchanged(self):
        for image in ("storage", "radio", "lf"):
            self.assertNotIn("akn_usb_msc", chk.contract(image)["names"])
        for image in ("storage", "radio", "lf", "usb"):
            self.assertTrue(chk.contract(image)["extra_partitions"])


if __name__ == "__main__":
    unittest.main()
