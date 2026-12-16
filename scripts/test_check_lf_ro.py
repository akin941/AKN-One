"""Unit tests for scripts/check_lf_ro.py (STARK-1107). Run: python3 -m unittest -s scripts."""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_lf_ro as clr  # noqa: E402

HEADER = """
stark_err_t stark_lf_transport_open(const stark_module_lease_t *lease);
stark_err_t stark_lf_transport_reader_start(void);
bool stark_lf_transport_ow_reset(void);
void stark_lf_transport_ow_write_bit(bool bit);
"""
OWNER = """
static void ow_write(void *ctx, bool bit)
{
    (void)ctx;
    stark_lf_transport_ow_write_bit(bit);
}
static stark_err_t go(void) { return stark_lf_transport_reader_start(); }
"""
ONEWIRE_H = """
#define OW_CMD_READ_ROM        0x33u
#define OW_CMD_SEARCH_ROM      0xF0u
#define OW_CMD_MATCH_ROM       0x55u
#define OW_CMD_SKIP_ROM        0xCCu
#define OW_CMD_CONVERT_T       0x44u
#define OW_CMD_READ_SCRATCHPAD 0xBEu
"""
ONEWIRE_C = """
bool ow_command_allowed(uint8_t cmd)
{
    switch (cmd) {
    case OW_CMD_READ_ROM:
    case OW_CMD_SEARCH_ROM:
    case OW_CMD_MATCH_ROM:
    case OW_CMD_SKIP_ROM:
    case OW_CMD_CONVERT_T:
    case OW_CMD_READ_SCRATCHPAD:
        return true;
    default:
        return false;
    }
}
static void write_byte(const ow_bus_t *bus, uint8_t v)
{
}
"""


class Tree:
    def __init__(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.put(clr.TRANSPORT_H, HEADER)
        self.put(clr.TRANSPORT_DIR + "/lf_transport_hw.c",
                 "void f(void) { stark_hal_pwm_square(1, 125000u, 3u); "
                 "stark_lf_transport_reader_stop(); }\n")
        self.put(clr.OWNER, OWNER)
        self.put("components/stark_onewire/include/onewire.h", ONEWIRE_H)
        self.put(clr.ONEWIRE_C, ONEWIRE_C)

    def put(self, rel, text):
        p = self.root / rel
        p.parent.mkdir(parents=True, exist_ok=True)
        p.write_text(text)

    def findings(self):
        return clr.check(self.root)


class CheckLfRo(unittest.TestCase):
    def setUp(self):
        self.t = Tree()

    def tearDown(self):
        self.t.tmp.cleanup()

    def has(self, text):
        return any(text in f for f in self.t.findings())

    def test_read_only_tree_passes(self):
        self.assertEqual(self.t.findings(), [])

    def test_real_tree_passes(self):
        self.assertEqual(clr.check(Path(__file__).resolve().parent.parent), [])

    def test_emulation_identifier_refused(self):
        self.t.put("components/stark_lf/em.c", "void lf_emulate_em4100(void) { }\n")
        self.assertTrue(self.has("lf_emulate_em4100"))

    def test_t5577_write_refused_in_the_app(self):
        self.t.put("apps/app_lf/x.c", "static int t5577_page;\n")
        self.assertTrue(self.has("t5577_page"))

    def test_nfc_ndef_write_is_out_of_scope(self):
        self.t.put("components/stark_nfc/stark_nfc.c", "static bool s_write_tag;\n")
        self.assertEqual(self.t.findings(), [])

    def test_comments_are_not_findings(self):
        self.t.put("components/stark_lf/c.c", "/* no emulate, no clone, no T5577 write */\n")
        self.assertEqual(self.t.findings(), [])

    def test_transport_called_outside_its_owner(self):
        self.t.put("apps/app_lf/app.c", "void f(void) { stark_lf_transport_reader_start(); }\n")
        self.assertTrue(self.has("outside components/stark_lf/stark_lf.c"))

    def test_bus_writer_called_twice(self):
        self.t.put(clr.OWNER, OWNER + "void g(void) { stark_lf_transport_ow_write_bit(true); }\n")
        self.assertTrue(self.has("must be called once"))

    def test_bus_writer_outside_the_adapter(self):
        self.t.put(clr.OWNER, "void g(void) { stark_lf_transport_ow_write_bit(true); }\n")
        self.assertTrue(self.has("write adapter only"))

    def test_carrier_outside_the_transport(self):
        self.t.put("components/stark_lf/c.c", "void f(void) { stark_hal_pwm_square(1, 2u, 3u); }\n")
        self.assertTrue(self.has("the carrier"))

    def test_header_send_path_refused(self):
        self.t.put(clr.TRANSPORT_H, HEADER + "void stark_lf_transport_modulate(const int *s);\n")
        self.assertTrue(self.has("stark_lf_transport_modulate"))

    def test_a_seventh_command_refused(self):
        self.t.put("components/stark_onewire/include/onewire.h",
                   ONEWIRE_H + "#define OW_CMD_WRITE_SCRATCHPAD 0x4Eu\n")
        self.t.put(clr.ONEWIRE_C, ONEWIRE_C.replace(
            "    case OW_CMD_READ_SCRATCHPAD:", "    case OW_CMD_READ_SCRATCHPAD:\n"
            "    case OW_CMD_WRITE_SCRATCHPAD:"))
        self.assertTrue(self.has("not exactly the six"))

    def test_public_byte_writer_refused(self):
        self.t.put(clr.ONEWIRE_C, ONEWIRE_C.replace("static void write_byte", "void write_byte"))
        self.assertTrue(self.has("must be static"))

    def test_missing_files_reported(self):
        (self.t.root / clr.TRANSPORT_H).unlink()
        (self.t.root / clr.ONEWIRE_C).unlink()
        self.assertTrue(self.has("stark_lf_transport.h: missing"))
        self.assertTrue(self.has("onewire.c: missing"))

    def test_main_exit_codes(self):
        self.assertEqual(clr.main(["--root", str(self.t.root)]), 0)
        self.t.put("components/stark_onewire/x.c", "int ow_clone_rom;\n")
        self.assertEqual(clr.main(["--root", str(self.t.root)]), 1)


if __name__ == "__main__":
    unittest.main()
