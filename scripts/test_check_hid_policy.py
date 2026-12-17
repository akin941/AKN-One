"""Unit tests for scripts/check_hid_policy.py (AKN-1207, AKN-1504). Run: python3 -m unittest -s scripts."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_hid_policy as chp  # noqa: E402

TRANSPORT_C = """
#include "tinyusb.h"
#include "tusb.h"
static const uint8_t k_report_desc[] = {TUD_HID_REPORT_DESC_KEYBOARD()};
static const tusb_desc_device_t k_device = {
    .idVendor = AKN_USB_VID,
    .iSerialNumber = 0,
};
static const uint8_t k_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, 34, 0, 100),
    TUD_HID_DESCRIPTOR(0, 0, HID_ITF_PROTOCOL_KEYBOARD, sizeof(k_report_desc), 0x81, 8, 10),
};
void f(void) { (void)tinyusb_driver_install(0); (void)tud_hid_ready(); }
"""
TRANSPORT_H = "#define AKN_USB_VID 0x303Au\n"
OWNER = "static void p(void) { (void)akn_usb_transport_install(); }\n"
APP = "static void w(void) { (void)akn_hid_arm(); }\n"
POLICY_H = """
#define HID_POLICY_MAX_BYTES    4096u
#define HID_POLICY_MAX_LINES    256u
#define HID_POLICY_MAX_KEYS     2048u
#define HID_POLICY_MAX_DELAY_MS 10000u
#define HID_POLICY_MAX_RUN_MS   120000u
#define HID_POLICY_REPORT_MS    10u
"""
PARSER_C = """
static int parse_line(const char *p, size_t n)
{
    if (starts_with(p, n, "TEXT", &rest)) { return 1; }
    if (starts_with(p, n, "KEY", &rest)) { return 2; }
    if (starts_with(p, n, "DELAY", &rest)) { return 3; }
    if (starts_with(p, n, "ENTER", &rest)) { return 4; }
    if (starts_with(p, n, "TAB", &rest)) { return 5; }
    return 0;
}
"""
MSC_C = """
#include "tinyusb.h"
#include "tinyusb_msc.h"
static const tusb_desc_device_t k_device = {
    .idVendor = AKN_USB_MSC_VID,
    .iSerialNumber = 0,
};
static const uint8_t k_config[] = {
    TUD_CONFIG_DESCRIPTOR(1, 1, 0, 32, 0, 100),
    TUD_MSC_DESCRIPTOR(0, 0, 0x01, 0x81, 64),
};
void g(void) { (void)tinyusb_driver_install(0); }
"""
MSC_H = "#define AKN_USB_MSC_VID 0x303Au\n"
MSC_OWNER = """
akn_err_t akn_fwupdate_arm(void) { return akn_usb_msc_export(AKN_USB_MSC_VOLUME_FWSTAGE); }
"""
STORAGE_OWNER = """
akn_err_t storage_go(void) { return akn_usb_msc_export(AKN_USB_MSC_VOLUME_STORAGE); }
"""
STORAGE_APP = "static void w(void) { (void)akn_storage_request_export(); }\n"
FW_APP = "static void a(void) { (void)akn_fwupdate_arm(); }\n"
SDK = ("CONFIG_TINYUSB_HID_COUNT=1\nCONFIG_TINYUSB_DEBUG_LEVEL=0\n"
       "CONFIG_TINYUSB_MSC_ENABLED=y\nCONFIG_TINYUSB_MSC_BUFSIZE=512\n")


class Tree:
    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.put(chp.TRANSPORT_C, TRANSPORT_C)
        self.put(chp.TRANSPORT_H, TRANSPORT_H)
        self.put(chp.OWNER, OWNER)
        self.put(chp.APP_DIR + "hid_work.c", APP)
        self.put(chp.POLICY_H, POLICY_H)
        self.put(chp.PARSER_C, PARSER_C)
        self.put(chp.SDKCONFIG, SDK)
        self.put(chp.MSC_C, MSC_C)
        self.put(chp.MSC_H, MSC_H)
        self.put(chp.MSC_OWNER, MSC_OWNER)
        self.put(chp.MSC_OWNERS[1], STORAGE_OWNER)
        self.put(chp.STORAGE_APP_DIR + "app_storage.c", STORAGE_APP)
        self.put(chp.FW_APP_DIR + "app_fwupdate.c", FW_APP)

    def put(self, rel, text):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)

    def edit(self, rel, old, new):
        p = self.root / rel
        text = p.read_text()
        assert old in text, old
        p.write_text(text.replace(old, new))


class CheckHidPolicy(unittest.TestCase):
    def setUp(self):
        self.t = Tree()

    def tearDown(self):
        self.t.tmp.cleanup()

    def findings(self):
        return chp.check(self.t.root)

    def has(self, text):
        found = self.findings()
        self.assertTrue(any(text in f for f in found), found)

    def test_policy_tree_passes(self):
        self.assertEqual(self.findings(), [])

    def test_real_tree_passes(self):
        self.assertEqual(chp.check(Path(__file__).resolve().parent.parent), [])

    def test_stack_call_outside_the_transport(self):
        self.t.put("components/akn_x/x.c", "void f(void) { tud_hid_report(0, 0, 8); }\n")
        self.has("USB stack call 'tud_hid_report'")

    def test_stack_header_outside_the_transport(self):
        self.t.put("apps/app_x/x.c", '#include "tusb.h"\n')
        self.has("USB stack header 'tusb.h'")

    def test_comments_and_strings_are_not_calls(self):
        self.t.put("components/akn_x/x.c",
                   '/* tud_hid_report( */ static const char *s = "tinyusb_driver_install(";\n')
        self.assertEqual(self.findings(), [])

    def test_transport_called_outside_its_owner(self):
        self.t.put("apps/app_hid/app.c", "void f(void) { akn_usb_transport_install(); }\n")
        self.has("outside components/akn_hid/akn_hid.c")

    def test_arm_outside_the_app(self):
        self.t.put("components/akn_x/x.c", "void f(void) { akn_hid_arm(); }\n")
        self.has("akn_hid_arm() called outside apps/app_hid/")

    def test_nothing_on_the_boot_path(self):
        self.t.put("main/akn_main.c", "void app_main(void) { akn_hid_load(0, 0, 0); }\n")
        self.has("on the boot path (main/)")

    def test_a_second_class_is_refused(self):
        self.t.edit(chp.TRANSPORT_C, "TUD_CONFIG_DESCRIPTOR(1, 1, 0, 34, 0, 100),",
                    "TUD_CONFIG_DESCRIPTOR(1, 1, 0, 34, 0, 100),\n"
                    "    TUD_MSC_DESCRIPTOR(1, 0, 2, 0x82, 64),")
        self.has("'TUD_MSC_DESCRIPTOR'")

    def test_a_second_hid_interface_is_refused(self):
        self.t.edit(chp.TRANSPORT_C, "    TUD_HID_DESCRIPTOR(0, 0,",
                    "    TUD_HID_DESCRIPTOR(1, 0, HID_ITF_PROTOCOL_KEYBOARD, 8, 0x82, 8, 10),\n"
                    "    TUD_HID_DESCRIPTOR(0, 0,")
        self.has("2 HID interface descriptors")

    def test_a_mouse_is_refused(self):
        self.t.edit(chp.TRANSPORT_C, "TUD_HID_REPORT_DESC_KEYBOARD()",
                    "TUD_HID_REPORT_DESC_MOUSE()")
        self.has("'TUD_HID_REPORT_DESC_MOUSE'")

    def test_another_vendor_id_is_refused(self):
        self.t.put(chp.TRANSPORT_H, "#define AKN_USB_VID 0x046Du\n")
        self.has("Espressif's 0x303A")
        self.t.put(chp.TRANSPORT_H, TRANSPORT_H)
        self.t.edit(chp.TRANSPORT_C, ".idVendor = AKN_USB_VID", ".idVendor = 0x05AC")
        self.has("idVendor must be AKN_USB_VID")

    def test_a_serial_number_is_refused(self):
        self.t.edit(chp.TRANSPORT_C, ".iSerialNumber = 0", ".iSerialNumber = 3")
        self.has("no serial number")

    def test_sdkconfig_classes(self):
        self.t.put(chp.SDKCONFIG, SDK + "CONFIG_TINYUSB_CDC_ENABLED=y\n")
        self.has("CONFIG_TINYUSB_CDC_ENABLED=y")
        self.t.put(chp.SDKCONFIG, SDK.replace("HID_COUNT=1", "HID_COUNT=2"))
        self.has("CONFIG_TINYUSB_HID_COUNT must be 1")
        self.t.put(chp.SDKCONFIG, SDK + "CONFIG_TINYUSB_VENDOR_COUNT=1\n")
        self.has("CONFIG_TINYUSB_VENDOR_COUNT=1")

    def test_policy_constants_hold(self):
        self.t.edit(chp.POLICY_H, "HID_POLICY_MAX_KEYS     2048u", "HID_POLICY_MAX_KEYS     4096u")
        self.has("HID_POLICY_MAX_KEYS is 4096")
        self.t.edit(chp.POLICY_H, "#define HID_POLICY_REPORT_MS    10u\n", "")
        self.has("HID_POLICY_REPORT_MS missing")

    def test_a_loop_command_is_refused(self):
        self.t.edit(chp.PARSER_C, '    return 0;',
                    '    if (starts_with(p, n, "REPEAT", &rest)) { return 6; }\n    return 0;')
        self.has("not exactly")

    def test_msc_called_outside_its_owner(self):
        self.t.put("apps/app_fwupdate/x.c", "void f(void) { akn_usb_msc_export(0); }\n")
        self.has("outside components/akn_fwupdate/akn_fwupdate.c / "
                 "components/akn_storage/akn_storage.c, the volume owners")

    def test_storage_owner_may_call_msc(self):
        self.assertEqual(self.findings(), [])

    def test_storage_export_armed_only_by_the_app(self):
        self.t.put("components/akn_x/x.c", "void f(void) { akn_storage_request_export(); }\n")
        self.has("outside apps/app_storage/ (only the Storage app arms and stops the USB export)")
        (self.t.root / "components/akn_x/x.c").unlink()
        self.t.put("main/akn_main.c", "void app_main(void) { akn_storage_request_export(); }\n")
        self.has("'akn_storage_request_export' on the boot path (main/)")
        (self.t.root / "main/akn_main.c").unlink()
        self.t.put("apps/app_hid/x.c", "void f(void) { akn_storage_request_export_stop(); }\n")
        self.has("'akn_storage_request_export_stop' called outside apps/app_storage/")
        (self.t.root / "apps/app_hid/x.c").unlink()
        self.t.put("apps/app_storage/x.c", "void f(void) { akn_storage_request_export_stop(); }\n")
        self.assertEqual(self.findings(), [])

    def test_msc_component_may_call_the_stack(self):
        self.assertEqual(self.findings(), [])
        self.t.put("components/akn_x/x.c", '#include "tinyusb_msc.h"\n')
        self.has("USB stack header 'tinyusb_msc.h'")

    def test_fwupdate_arm_outside_the_app(self):
        self.t.put("components/akn_x/x.c", "void f(void) { akn_fwupdate_arm(); }\n")
        self.has("akn_fwupdate_arm() called outside apps/app_fwupdate/")

    def test_boot_path_may_init_but_not_arm_fwupdate(self):
        self.t.put("main/akn_main.c", "void app_main(void) { akn_fwupdate_init(); }\n")
        self.assertEqual(self.findings(), [])
        self.t.put("main/akn_main.c", "void app_main(void) { akn_fwupdate_check(0, 0, 0); }\n")
        self.has("'akn_fwupdate_check' on the boot path (main/)")

    def test_msc_descriptors(self):
        self.t.edit(chp.MSC_C, "    TUD_MSC_DESCRIPTOR(0, 0, 0x01, 0x81, 64),",
                    "    TUD_MSC_DESCRIPTOR(0, 0, 0x01, 0x81, 64),\n"
                    "    TUD_HID_DESCRIPTOR(1, 0, HID_ITF_PROTOCOL_KEYBOARD, 8, 0x82, 8, 10),")
        self.has("'TUD_HID_DESCRIPTOR': only one MSC interface")
        self.t.put(chp.MSC_C, MSC_C.replace("    TUD_MSC_DESCRIPTOR(0, 0, 0x01, 0x81, 64),\n", ""))
        self.has("0 MSC interface descriptors")
        self.t.put(chp.MSC_C, MSC_C.replace(".iSerialNumber = 0", ".iSerialNumber = 3"))
        self.has("usb_msc_hw.c: the device must have no serial number")
        self.t.put(chp.MSC_C, MSC_C.replace("AKN_USB_MSC_VID,", "0x05AC,"))
        self.has("idVendor must be AKN_USB_MSC_VID")
        self.t.put(chp.MSC_C, MSC_C)
        self.t.put(chp.MSC_H, "#define AKN_USB_MSC_VID 0x046Du\n")
        self.has("AKN_USB_MSC_VID must be Espressif's 0x303A")

    def test_msc_sdkconfig(self):
        self.t.put(chp.SDKCONFIG, SDK.replace("BUFSIZE=512", "BUFSIZE=4096"))
        self.has("CONFIG_TINYUSB_MSC_BUFSIZE=4096")
        self.t.put(chp.SDKCONFIG, SDK + "CONFIG_TINYUSB_MSC_ASYNC_IO=y\n")
        self.has("no MSC worker task")

    def test_main_exit_codes(self):
        self.assertEqual(chp.main(["--root", str(self.t.root)]), 0)
        self.t.put("main/x.c", "void f(void) { akn_hid_run(0, 0, 0); }\n")
        self.assertEqual(chp.main(["--root", str(self.t.root)]), 1)


if __name__ == "__main__":
    unittest.main()
