/*
 * test_ui_nfc.c — the real NFC app on the host UI test port (TASKS.md
 * AKN-0404) with a fake akn_nfc: no module (nothing polled), waiting, a
 * tag with its NDEF records, identification-only and read-only tags (Write
 * disabled), the exact confirmation text, cancel writes nothing, write done /
 * failed / refused, BACK from the payloads to the view, Save dump refused
 * without a card and saved as nfc_NNNN.nfc with one (AKN-0405), and
 * polling stops with the app. Frames pinned after inspection.
 */
#include <stdio.h>
#include <string.h>
#include "ndef.h"
#include "akn_app.h"
#include "akn_caps.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_nfc.h"
#include "ui_port_storage.h"
#include "mifare.h"
#include "nfc_dump.h"
#include "unity.h"

extern const akn_app_t app_nfc;
static const akn_app_t *const k_apps[] = {&app_nfc};
static akn_nfc_read_t s_tag;

void setUp(void)
{}
void tearDown(void)
{}

static void frame(void)
{
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    frame();
}

static void pin(const char *name, uint64_t want)
{
    uint64_t h = ui_port_fb_hash();
    if (h != want) {
        char path[64];
        snprintf(path, sizeof path, "ui_nfc_%s.ppm", name);
        (void)ui_port_dump_ppm(path);
        printf("nfc %s hash 0x%016llx (see %s)\n", name, (unsigned long long)h, path);
    }
    TEST_ASSERT_EQUAL_HEX64(want, h);
}

/* An NTAG213-like tag: 7-byte UID, an NDEF message of the given records. */
static void make_tag(nfc_tech_t tech, uint8_t sak, bool writable, const ndef_record_t *recs,
                     size_t n)
{
    memset(&s_tag, 0, sizeof s_tag);
    static const uint8_t uid[] = {0x04, 0x30, 0x3B, 0x46, 0x51, 0x5C, 0x67};
    memcpy(s_tag.tag.uid, uid, sizeof uid);
    s_tag.tag.uid_len = sizeof uid;
    s_tag.tag.atqa = 0x0044;
    s_tag.tag.sak = sak;
    s_tag.tag.tech = tech;
    s_tag.tag.pages = sak == 0x00 ? 45 : 0;
    s_tag.writable = writable;
    s_tag.ndef_capacity = sak == 0x00 ? 141 : 0;
    if (recs != NULL) {
        s_tag.ndef_present = true;
        s_tag.ndef_len = (uint16_t)ndef_encode(recs, n, s_tag.ndef, sizeof s_tag.ndef);
    }
}

static void test_no_module(void)
{
    hal_host_set_now_us(0);
    ui_port_nfc_reset();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    akn_app_set_caps(AKN_CAP_NFC); /* the launcher's gate; this tests the app's own views */
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("nfc"));
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: no module"));
    TEST_ASSERT_FALSE(ui_port_nfc_polling());
    pin("no_module", UINT64_C(0x510f4add15a0e62b));
    press(AKN_KEY_OK); /* nothing selectable */
    TEST_ASSERT_EQUAL(0, ui_port_nfc_writes());
    press(AKN_KEY_BACK);
}

static void test_tag_view_and_write(void)
{
    ui_port_nfc_reset();
    ui_port_nfc_set_module(AKN_NFC_READY);
    ui_port_reset_records();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("nfc"));
    frame();
    TEST_ASSERT_TRUE(ui_port_nfc_polling()); /* the field is on while the app is open */
    pin("waiting", UINT64_C(0xb05bbe68fbe23a1a));

    uint8_t p1[64];
    uint8_t p2[64];
    ndef_record_t recs[2];
    TEST_ASSERT_EQUAL(AKN_OK,
                      ndef_uri_make("https://example.com/akn", p1, sizeof p1, &recs[0]));
    TEST_ASSERT_EQUAL(AKN_OK, ndef_text_make("en", "AKN ONE lab", p2, sizeof p2, &recs[1]));
    make_tag(NFC_TECH_NTAG213, 0x00, true, recs, 2);
    ui_port_nfc_set_tag(&s_tag);
    frame();
    pin("ntag_two_records", UINT64_C(0x7ecb9aa204f7990a));

    /* Write URI is the only selectable row */
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* https://example.com/akn */
    TEST_ASSERT_TRUE(
        ui_port_log_contains("nfcapp: confirm 04303B46515C67: URI https://example.com/akn (20 B "
                             "of 141). Own tags only."));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Write NFC tag?\""));
    press(AKN_KEY_BACK); /* cancel */
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: write cancelled"));
    TEST_ASSERT_EQUAL(0, ui_port_nfc_writes());

    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* confirm */
    frame();
    TEST_ASSERT_EQUAL(1, ui_port_nfc_writes());
    size_t len = 0;
    const uint8_t *msg = ui_port_nfc_last_write(&len);
    ndef_message_t m;
    char uri[48];
    TEST_ASSERT_EQUAL(AKN_OK, ndef_parse(msg, len, &m));
    TEST_ASSERT_EQUAL(AKN_OK, ndef_uri_get(&m.rec[0], uri, sizeof uri));
    TEST_ASSERT_EQUAL_STRING("https://example.com/akn", uri);
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: wrote 04303B46515C67"));

    /* back in the view: the Text payload this time, and the write fails */
    ui_port_nfc_write_outcome(AKN_ERR_NO_SPACE, AKN_OK);
    press(AKN_KEY_OK);
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Text: AKN ONE lab */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("Text en: AKN ONE lab (18 B of 141)"));
    press(AKN_KEY_OK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: write failed: "));

    /* the service refuses (a write still pending) */
    ui_port_nfc_write_outcome(AKN_OK, AKN_ERR_BUSY);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: write refused: "));
    TEST_ASSERT_EQUAL(2, ui_port_nfc_writes());
    press(AKN_KEY_BACK); /* the payloads -> the view, not the launcher */
    TEST_ASSERT_TRUE(ui_port_nfc_polling());

    /* Save dump (AKN-0405): no card, then a card and the worker */
    ui_port_storage_set(AKN_STORAGE_ABSENT, 0, 0);
    frame();
    press(AKN_KEY_DOWN); /* Write URI -> Save dump */
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: save refused: no card"));
    ui_port_storage_clear_files();
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    ui_port_worker_inline(true);
    frame();
    press(AKN_KEY_OK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: saved nfc_0001.nfc"));
    const char *text = ui_port_storage_file("nfc_0001.nfc");
    TEST_ASSERT_NOT_NULL(text);
    static nfc_dump_t back;
    TEST_ASSERT_EQUAL(AKN_OK, nfc_dump_parse(text, strlen(text), &back));
    TEST_ASSERT_EQUAL(45, back.n_pages);
    TEST_ASSERT_EQUAL_HEX8(44, back.mem[44 * 4]);
    press(AKN_KEY_DOWN); /* the view was rebuilt on DUMP_DONE: selection on Write URI */
    press(AKN_KEY_OK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: saved nfc_0002.nfc"));
    ui_port_worker_inline(false);
}

static void test_tags_that_cannot_be_written(void)
{
    make_tag(NFC_TECH_CLASSIC_1K, 0x08, false, NULL, 0);
    s_tag.tag.atqa = 0x0004;
    ui_port_nfc_set_tag(&s_tag);
    frame();
    pin("classic", UINT64_C(0xa6bdf9e03b590609));
    ui_port_reset_records();
    press(AKN_KEY_OK); /* MIFARE tools is the only action for a Classic card */
    TEST_ASSERT_FALSE(ui_port_log_contains("nfcapp: confirm"));
    press(AKN_KEY_BACK); /* MIFARE tools -> tag view */

    uint8_t p[64];
    ndef_record_t r;
    TEST_ASSERT_EQUAL(AKN_OK, ndef_text_make("en", "AKN ONE lab", p, sizeof p, &r));
    make_tag(NFC_TECH_NTAG213, 0x00, false, &r, 1); /* read-only */
    ui_port_nfc_set_tag(&s_tag);
    frame();
    pin("read_only", UINT64_C(0x40df948c4af1baae));
    ui_port_storage_set(AKN_STORAGE_ABSENT, 0, 0);
    press(AKN_KEY_OK); /* Write URI is disabled; Save dump refuses without a card */
    TEST_ASSERT_FALSE(ui_port_log_contains("nfcapp: confirm"));
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: save refused: no card"));

    make_tag(NFC_TECH_NTAG213, 0x00, true, NULL, 0); /* no NDEF yet, but formatted */
    s_tag.read_err = AKN_ERR_NOT_FOUND;            /* the read stopped */
    ui_port_nfc_set_tag(&s_tag);
    frame();
    press(AKN_KEY_OK);
    TEST_ASSERT_FALSE(ui_port_log_contains("nfcapp: confirm"));

    ui_port_nfc_set_tag(NULL); /* left */
    frame();
    ui_port_nfc_set_module(AKN_NFC_LOST);
    frame();
    pin("module_lost", UINT64_C(0x1f6ef515d1b10322));
    press(AKN_KEY_BACK);
    TEST_ASSERT_FALSE(ui_port_nfc_polling()); /* polling stops with the app */
}

/* AKN-0013 (ADR-0054): MIFARE tools on a Classic tag — dictionary dump saved as
 * mf_NNNN.mfd, a confirmed data-block write, and a sector trailer write that needs
 * the second explicit ARM confirmation (cancelling it writes nothing). */
static void test_mifare_flow(void)
{
    hal_host_set_now_us(0);
    ui_port_nfc_reset();
    ui_port_storage_clear_files();
    ui_port_storage_set_text_max(16384);
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 1u << 20, 1u << 20);
    ui_port_worker_inline(true);
    ui_port_nfc_set_module(AKN_NFC_READY);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("nfc"));
    frame();

    make_tag(NFC_TECH_CLASSIC_1K, 0x08, false, NULL, 0);
    s_tag.tag.atqa = 0x0004;
    ui_port_nfc_set_tag(&s_tag);
    frame();
    ui_port_reset_records();

    /* View: Save dump is first enabled, then MIFARE tools. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    press(AKN_KEY_OK); /* Dump sectors */
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Dump MIFARE card?\""));
    press(AKN_KEY_BACK); /* cancel */
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: mifare dump cancelled"));

    ui_port_log_clear();
    press(AKN_KEY_OK); /* Dump sectors */
    press(AKN_KEY_OK); /* confirm */
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: mifare dump "));
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: mifare saved mf_0001.mfd"));
    const char *mf = ui_port_storage_file("mf_0001.mfd");
    TEST_ASSERT_NOT_NULL(mf);
    TEST_ASSERT_NOT_NULL(strstr(mf, "akn-mifare 2\n"));
    TEST_ASSERT_NOT_NULL(strstr(mf, "date uptime 42s\n"));
    TEST_ASSERT_NOT_NULL(strstr(mf, "keys 1\n"));
    TEST_ASSERT_NOT_NULL(strstr(mf, "failed 15\n"));
    TEST_ASSERT_NOT_NULL(strstr(mf, "sector 0 key A 0 FFFFFFFFFFFF ok\n"));
    TEST_ASSERT_NOT_NULL(strstr(mf, "block 0 000102030405060708090A0B0C0D0E0F\n"));
    static mifare_dump_t back;
    TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_parse(mf, strlen(mf), &back));
    TEST_ASSERT_EQUAL_HEX32(42, back.uptime_s);
    TEST_ASSERT_EQUAL(1, back.sectors_authed);
    TEST_ASSERT_EQUAL(15, back.sectors_failed);
    TEST_ASSERT_EQUAL(64, back.n_blocks);

    /* Read data block 4: dictionary auth, no confirmation. */
    press(AKN_KEY_DOWN); /* view: only MIFARE tools is selectable */
    press(AKN_KEY_OK);
    for (int i = 0; i < 9; i++) {
        press(AKN_KEY_DOWN); /* Dump -> Read block 4 */
    }
    press(AKN_KEY_OK);
    frame();
    TEST_ASSERT_EQUAL(1, ui_port_nfc_mifare_reads());
    TEST_ASSERT_EQUAL_HEX8(4, ui_port_nfc_last_mifare_read_block());
    TEST_ASSERT_TRUE(ui_port_log_contains(
        "nfcapp: mifare read block 4 404142434445464748494A4B4C4D4E4F"));

    /* Data block 4 write: one confirmation, unarmed write. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK); /* view -> MIFARE tools (the read returned to the view) */
    for (int i = 0; i < 10; i++) {
        press(AKN_KEY_DOWN); /* Dump -> Write block 4 */
    }
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("write block 4"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Write MIFARE block?\""));
    press(AKN_KEY_OK);
    frame();
    TEST_ASSERT_EQUAL(1, ui_port_nfc_mifare_writes());
    TEST_ASSERT_EQUAL_HEX8(4, ui_port_nfc_last_mifare_block());
    TEST_ASSERT_FALSE(ui_port_nfc_last_mifare_armed());
    const uint8_t *wd = ui_port_nfc_last_mifare_data();
    TEST_ASSERT_EQUAL_MEMORY("AKN-ONE-MIFARE", wd, 14);
    TEST_ASSERT_EQUAL_HEX8(4, wd[14]);
    TEST_ASSERT_EQUAL_HEX8(1, wd[15]);
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: mifare wrote block 4"));

    /* Trailer block 7: first confirm, then an explicit ARM confirm. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_OK);
    for (int i = 0; i < 16; i++) {
        press(AKN_KEY_DOWN); /* Dump -> Write block 7 trailer */
    }
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("SECTOR TRAILER"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Write sector trailer?\""));
    press(AKN_KEY_OK); /* to the arming step */
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"ARM trailer write?\""));
    press(AKN_KEY_BACK); /* cancel arming: nothing written */
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: mifare write cancelled"));
    TEST_ASSERT_EQUAL(1, ui_port_nfc_mifare_writes());

    press(AKN_KEY_OK); /* first confirm again */
    press(AKN_KEY_OK); /* ARM */
    press(AKN_KEY_OK); /* arm dialog confirm */
    frame();
    TEST_ASSERT_EQUAL(2, ui_port_nfc_mifare_writes());
    TEST_ASSERT_EQUAL_HEX8(7, ui_port_nfc_last_mifare_block());
    TEST_ASSERT_TRUE(ui_port_nfc_last_mifare_armed());
    TEST_ASSERT_TRUE(ui_port_log_contains("nfcapp: mifare wrote block 7"));
    ui_port_worker_inline(false);
    press(AKN_KEY_BACK);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_no_module);
    RUN_TEST(test_tag_view_and_write);
    RUN_TEST(test_tags_that_cannot_be_written);
    RUN_TEST(test_mifare_flow);
    return UNITY_END();
}
