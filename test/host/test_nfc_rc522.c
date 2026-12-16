/*
 * test_nfc_rc522.c — the production reader, writer and dump through the RC522 frontend
 * against the fake MFRC522 (STARK-1603, ADR-0045), over the same spec-derived catalogue
 * the PN532 path reads (test/fake/fake_tag_catalog.h): every tag identified and read as on
 * the PN532 path, dumps, NDEF write round trips, a tag leaving mid-read and mid-write, and
 * no MFAuthent ever (checked after every test).
 */
#include <string.h>
#include "fake_rc522.h"
#include "fake_tag_catalog.h"
#include "ndef.h"
#include "nfc_frontend.h"
#include "nfc_ident.h"
#include "nfc_reader.h"
#include "nfc_type2.h"
#include "nfc_writer.h"
#include "unity.h"

#define BLANK_215  1 /* catalogue indexes */
#define CLASSIC_1K 2
#define READ_ONLY  3
#define LONG_NDEF  12

static uint32_t s_now;

static stark_err_t io_write(void *ctx, uint8_t reg, const uint8_t *buf, size_t len)
{
    (void)ctx;
    return fake_rc522_write(reg, buf, len);
}

static stark_err_t io_read(void *ctx, uint8_t reg, uint8_t *buf, size_t len)
{
    (void)ctx;
    return fake_rc522_read(reg, buf, len);
}

static uint32_t io_now(void *ctx)
{
    (void)ctx;
    return s_now;
}

static void io_delay(void *ctx, uint32_t ms)
{
    (void)ctx;
    s_now += ms;
}

static const rc522_io_t k_io = {io_write, io_read, io_now, io_delay, NULL};
static rc522_t s_d;
static nfc_frontend_t s_fe;
static stark_nfc_read_t s_out;
static stark_nfc_read_t s_again;
static nfc_dump_t s_dump;
static uint8_t s_msg[NFC_NDEF_MAX];

void setUp(void)
{
    fake_rc522_reset(0x92);
    rc522_bind(&s_d, &k_io);
    nfc_frontend_rc522(&s_fe, &s_d);
    nfc_chip_t chip;
    TEST_ASSERT_EQUAL(STARK_OK, s_fe.detect(s_fe.ctx, &chip));
    TEST_ASSERT_EQUAL_HEX8(0x92, chip.ver);
    TEST_ASSERT_EQUAL_STRING("rc522", s_fe.name);
    TEST_ASSERT_EQUAL(STARK_OK, s_fe.field(s_fe.ctx, true));
}

/* SECURITY_SCOPE §3: no authentication was ever started, and every WRITE stayed inside
 * the tag's data area (never UID, lock, CC, OTP or configuration pages). */
void tearDown(void)
{
    const fake_rc522_stats_t *st = fake_rc522_stats();
    TEST_ASSERT_EQUAL_UINT32(0, st->mfauthent);
    TEST_ASSERT_EQUAL_UINT32(0, st->other_cmds);
    const fake_tag_t *t = fake_rc522_current_tag();
    if (t != NULL && t->type2) {
        for (uint32_t i = 0; i < st->writes && i < FAKE_MAX_WRITES; i++) {
            TEST_ASSERT_GREATER_OR_EQUAL(NFC_T2_DATA_PAGE, st->write_page[i]);
            TEST_ASSERT_LESS_THAN(NFC_T2_DATA_PAGE + t->mem[14] * 2u, st->write_page[i]);
        }
    }
}

static void place(const fake_catalog_entry_t *e)
{
    fake_rc522_tag(&e->tag);
    if (e->vanish_after >= 0) {
        fake_rc522_vanish_after((unsigned)e->vanish_after);
    }
}

static void read_tag(stark_nfc_read_t *out)
{
    bool found = false;
    nfc_tag_t tag;
    TEST_ASSERT_EQUAL(STARK_OK, nfc_reader_poll(&s_fe, &found, &tag));
    TEST_ASSERT_TRUE(found);
    nfc_reader_read(&s_fe, &tag, out);
}

static void assert_entry(const fake_catalog_entry_t *e, const stark_nfc_read_t *r)
{
    const char *l = e->label;
    TEST_ASSERT_EQUAL_MESSAGE(e->tag.uid_len, r->tag.uid_len, l);
    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(e->tag.uid, r->tag.uid, e->tag.uid_len, l);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(e->tag.atqa, r->tag.atqa, l);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(e->tag.sak, r->tag.sak, l);
    TEST_ASSERT_EQUAL_STRING_MESSAGE(e->tech, nfc_tech_name(r->tag.tech), l);
    TEST_ASSERT_EQUAL_MESSAGE(e->read_err, r->read_err, l);
    TEST_ASSERT_EQUAL_MESSAGE(e->ndef_present, r->ndef_present, l);
    TEST_ASSERT_EQUAL_MESSAGE(e->writable, r->writable, l);
    TEST_ASSERT_EQUAL_MESSAGE(e->capacity ? nfc_t2_ndef_capacity(e->capacity) : 0, r->ndef_capacity,
                              l);
    TEST_ASSERT_EQUAL_MESSAGE(e->ndef_len, r->ndef_len, l);
    if (e->ndef_len > 0) {
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(e->ndef, r->ndef, e->ndef_len, l);
    }
}

/* The same catalogue, the same expectations as test_nfc_reader.c's PN532 path. */
static void test_every_catalogue_tag(void)
{
    TEST_ASSERT_GREATER_OR_EQUAL(20, FAKE_CATALOG_COUNT);
    for (size_t i = 0; i < FAKE_CATALOG_COUNT; i++) {
        setUp();
        place(&k_fake_catalog[i]);
        read_tag(&s_out);
        assert_entry(&k_fake_catalog[i], &s_out);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, s_d.stats.crc_errors, k_fake_catalog[i].label);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(0, s_d.stats.protocol_errors, k_fake_catalog[i].label);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(1, fake_rc522_stats()->hlta, k_fake_catalog[i].label);
    }
}

static void test_twenty_consecutive_reads(void)
{
    place(&k_fake_catalog[0]);
    read_tag(&s_out);
    for (int i = 0; i < 20; i++) {
        read_tag(&s_again); /* each read woke the halted tag with WUPA */
        TEST_ASSERT_EQUAL_MEMORY(&s_out, &s_again, sizeof s_out);
    }
    TEST_ASSERT_EQUAL_UINT32(0, s_d.stats.crc_errors + s_d.stats.protocol_errors +
                                    s_d.stats.chip_timeouts + s_d.stats.bus_errors);
}

/* The tag leaves after each possible exchange: the identification stays, the read says
 * why it stopped, and nothing half-read is left. */
static void test_vanish_at_every_exchange(void)
{
    const fake_catalog_entry_t *e = &k_fake_catalog[LONG_NDEF];
    TEST_ASSERT_EQUAL_STRING("long-form NDEF length", e->label);
    bool completed = false;
    for (unsigned k = 0; k < 40 && !completed; k++) {
        setUp();
        fake_rc522_tag(&e->tag);
        fake_rc522_vanish_after(k);
        read_tag(&s_out);
        TEST_ASSERT_EQUAL_MEMORY(e->tag.uid, s_out.tag.uid, e->tag.uid_len);
        if (s_out.read_err == STARK_OK) {
            assert_entry(e, &s_out);
            completed = true;
            TEST_ASSERT_GREATER_THAN(3, k);
            continue;
        }
        TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, s_out.read_err);
        TEST_ASSERT_FALSE(s_out.ndef_present);
        TEST_ASSERT_EQUAL(0, s_out.ndef_len);
        uint8_t zero[NFC_NDEF_MAX] = {0};
        TEST_ASSERT_EQUAL_MEMORY(zero, s_out.ndef, sizeof zero);
    }
    TEST_ASSERT_TRUE(completed);
}

/* A corrupt reply mid-read stops the read as the PN532 path's refusal does. */
static void test_crc_error_mid_read(void)
{
    place(&k_fake_catalog[7]); /* two records: several READs */
    bool found = false;
    nfc_tag_t tag;
    TEST_ASSERT_EQUAL(STARK_OK, nfc_reader_poll(&s_fe, &found, &tag));
    fake_rc522_fault(FAKE_RC522_BAD_CRC, 1); /* GET_VERSION's reply */
    nfc_reader_read(&s_fe, &tag, &s_out);
    /* NOTE: a corrupt reply reads as a refusal (as the PN532 reports its CRC error
     * status): the reader selects again, and with no version the NTAG216 identifies from
     * ATQA/SAK alone, as on the PN532 path. */
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.crc_errors);
    TEST_ASSERT_EQUAL(NFC_TECH_ULTRALIGHT, s_out.tag.tech);
    read_tag(&s_out); /* the next read is clean */
    assert_entry(&k_fake_catalog[7], &s_out);
}

static void test_no_tag_and_swap(void)
{
    bool found = true;
    nfc_tag_t tag;
    TEST_ASSERT_EQUAL(STARK_OK, nfc_reader_poll(&s_fe, &found, &tag));
    TEST_ASSERT_FALSE(found);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, nfc_reader_reselect(&s_fe, &tag));
    place(&k_fake_catalog[0]);
    read_tag(&s_out);
    TEST_ASSERT_EQUAL(STARK_OK, nfc_reader_reselect(&s_fe, &s_out.tag));
    place(&k_fake_catalog[3]);
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, nfc_reader_reselect(&s_fe, &s_out.tag));
    /* Swapped between poll and read: the new tag is not selected, so nothing answers. */
    place(&k_fake_catalog[4]);
    TEST_ASSERT_EQUAL(STARK_OK, nfc_reader_poll(&s_fe, &found, &tag));
    place(&k_fake_catalog[0]);
    nfc_reader_read(&s_fe, &tag, &s_out);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, s_out.read_err);
    TEST_ASSERT_EQUAL(NFC_TECH_ULTRALIGHT, s_out.tag.tech);
    TEST_ASSERT_FALSE(s_out.ndef_present);
}

static void test_dump_every_catalogue_tag(void)
{
    for (size_t i = 0; i < FAKE_CATALOG_COUNT; i++) {
        const fake_catalog_entry_t *e = &k_fake_catalog[i];
        if (e->vanish_after >= 0) {
            continue;
        }
        setUp();
        fake_rc522_tag(&e->tag);
        read_tag(&s_out);
        TEST_ASSERT_EQUAL_MESSAGE(STARK_OK, nfc_reader_dump(&s_fe, &s_out.tag, &s_dump), e->label);
        if (e->tag.type2 && s_out.tag.pages > 0) {
            TEST_ASSERT_EQUAL_MESSAGE(s_out.tag.pages, s_dump.n_pages, e->label);
            TEST_ASSERT_EQUAL_MEMORY_MESSAGE(e->tag.mem, s_dump.mem, s_dump.n_pages * 4u, e->label);
        } else {
            TEST_ASSERT_EQUAL_MESSAGE(0, s_dump.n_pages, e->label);
        }
    }
    setUp();
    fake_rc522_tag(&k_fake_catalog[0].tag);
    read_tag(&s_out);
    fake_rc522_tag(&k_fake_catalog[3].tag);
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, nfc_reader_dump(&s_fe, &s_out.tag, &s_dump));
    fake_rc522_tag(NULL);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, nfc_reader_dump(&s_fe, &s_out.tag, &s_dump));
}

static nfc_tag_t tag_of(const fake_tag_t *t)
{
    nfc_tag_t tag;
    memset(&tag, 0, sizeof tag);
    memcpy(tag.uid, t->uid, t->uid_len);
    tag.uid_len = t->uid_len;
    return tag;
}

static size_t uri_message(const char *uri)
{
    uint8_t payload[128];
    ndef_record_t r;
    TEST_ASSERT_EQUAL(STARK_OK, ndef_uri_make(uri, payload, sizeof payload, &r));
    return ndef_encode(&r, 1, s_msg, sizeof s_msg);
}

static void test_write_round_trip(void)
{
    const fake_tag_t *t = &k_fake_catalog[BLANK_215].tag;
    fake_rc522_tag(t);
    nfc_tag_t tag = tag_of(t);
    size_t n = uri_message("https://example.com/stark");
    uint16_t pages = 0;
    TEST_ASSERT_EQUAL(STARK_OK, nfc_writer_write(&s_fe, &tag, s_msg, n, &pages));
    TEST_ASSERT_EQUAL((2 + n + 1 + 3) / 4, pages);
    TEST_ASSERT_EQUAL_UINT32(pages, fake_rc522_stats()->writes);
    read_tag(&s_out);
    TEST_ASSERT_EQUAL(STARK_OK, s_out.read_err);
    TEST_ASSERT_TRUE(s_out.ndef_present);
    TEST_ASSERT_EQUAL(n, s_out.ndef_len);
    TEST_ASSERT_EQUAL_MEMORY(s_msg, s_out.ndef, n);
    /* The largest message the CC allows, then one byte more. */
    uint16_t cap = nfc_t2_ndef_capacity(496);
    memset(s_msg, 0xA5, sizeof s_msg);
    TEST_ASSERT_EQUAL(STARK_OK, nfc_writer_write(&s_fe, &tag, s_msg, cap, &pages));
    read_tag(&s_out);
    TEST_ASSERT_EQUAL(cap, s_out.ndef_len);
    TEST_ASSERT_EQUAL(STARK_ERR_NO_SPACE, nfc_writer_write(&s_fe, &tag, s_msg, cap + 1u, &pages));
}

static void test_write_refusals(void)
{
    uint16_t pages = 0;
    size_t n = uri_message("https://example.org/lab");
    const fake_tag_t *ro = &k_fake_catalog[READ_ONLY].tag;
    fake_rc522_tag(ro);
    nfc_tag_t tag = tag_of(ro);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_SUPPORTED, nfc_writer_write(&s_fe, &tag, s_msg, n, &pages));
    TEST_ASSERT_EQUAL_UINT32(0, fake_rc522_stats()->writes);
    nfc_tag_t other = tag_of(&k_fake_catalog[BLANK_215].tag);
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, nfc_writer_write(&s_fe, &other, s_msg, n, &pages));
    fake_rc522_tag(NULL);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, nfc_writer_write(&s_fe, &other, s_msg, n, &pages));
    const fake_tag_t *classic = &k_fake_catalog[CLASSIC_1K].tag;
    fake_rc522_tag(classic);
    tag = tag_of(classic); /* identified only: its READ is refused, nothing written */
    TEST_ASSERT_EQUAL(STARK_ERR_IO, nfc_writer_write(&s_fe, &tag, s_msg, n, &pages));
    TEST_ASSERT_EQUAL_UINT32(0, fake_rc522_stats()->writes);
    TEST_ASSERT_EQUAL(0, pages);
}

/* The tag leaves after each write: never reported as done. */
static void test_write_tag_leaves(void)
{
    const fake_tag_t *t = &k_fake_catalog[BLANK_215].tag;
    size_t n = uri_message("https://example.com/stark");
    bool completed = false;
    for (unsigned k = 0; k < 20 && !completed; k++) {
        setUp();
        fake_rc522_tag(t);
        fake_rc522_vanish_after(k);
        nfc_tag_t tag = tag_of(t);
        uint16_t pages = 0;
        stark_err_t err = nfc_writer_write(&s_fe, &tag, s_msg, n, &pages);
        if (err == STARK_OK) {
            completed = true;
            continue;
        }
        TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, err);
    }
    TEST_ASSERT_TRUE(completed);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_every_catalogue_tag);
    RUN_TEST(test_twenty_consecutive_reads);
    RUN_TEST(test_vanish_at_every_exchange);
    RUN_TEST(test_crc_error_mid_read);
    RUN_TEST(test_no_tag_and_swap);
    RUN_TEST(test_dump_every_catalogue_tag);
    RUN_TEST(test_write_round_trip);
    RUN_TEST(test_write_refusals);
    RUN_TEST(test_write_tag_leaves);
    return UNITY_END();
}
