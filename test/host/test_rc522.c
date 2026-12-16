/*
 * test_rc522.c — the MFRC522 driver against the fake MFRC522 (STARK-1603, ADR-0045):
 * CRC_A against ISO/IEC 14443-3 Annex B, detection and VersionReg, the field, WUPA,
 * anticollision and select over 4-, 7- and 10-byte UIDs, a resolved collision, CRC
 * and parity errors, timeouts, HLTA, the 4-bit ACK/NAK — and that MFAuthent is never
 * written (checked after every test).
 */
#include <string.h>
#include "fake_rc522.h"
#include "fake_tag_catalog.h"
#include "rc522.h"
#include "unity.h"

#define NTAG213    0 /* catalogue indexes */
#define CLASSIC_1K 2
#define ULTRALIGHT 4
#define ISO_DEP_10 24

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

static void start(uint8_t version)
{
    fake_rc522_reset(version);
    rc522_bind(&s_d, &k_io);
    uint8_t v = 0;
    TEST_ASSERT_EQUAL(STARK_OK, rc522_detect(&s_d, &v));
    TEST_ASSERT_EQUAL_HEX8(version, v);
    TEST_ASSERT_EQUAL(STARK_OK, rc522_field(&s_d, true));
}

void setUp(void)
{
    s_now = 0;
    start(0x92);
}

/* SECURITY_SCOPE §3: whatever a test did, no authentication was ever started. */
void tearDown(void)
{
    TEST_ASSERT_EQUAL_UINT32(0, fake_rc522_stats()->mfauthent);
    TEST_ASSERT_EQUAL_UINT32(0, fake_rc522_stats()->other_cmds);
}

static void activate(bool *found, nfc_tag_t *tag)
{
    TEST_ASSERT_EQUAL(STARK_OK, rc522_activate(&s_d, found, tag));
}

static void test_crc_a_annex_b(void)
{
    /* ISO/IEC 14443-3 Annex B.1 / B.2: 00 00 -> A0 1E, 12 34 -> 26 CF. */
    TEST_ASSERT_EQUAL_HEX16(0x1EA0, rc522_crc_a((const uint8_t[]){0x00, 0x00}, 2));
    TEST_ASSERT_EQUAL_HEX16(0xCF26, rc522_crc_a((const uint8_t[]){0x12, 0x34}, 2));
    /* Frames every reader sends: HLTA 50 00 57 CD, READ 0 30 00 02 A8. */
    TEST_ASSERT_EQUAL_HEX16(0xCD57, rc522_crc_a((const uint8_t[]){0x50, 0x00}, 2));
    TEST_ASSERT_EQUAL_HEX16(0xA802, rc522_crc_a((const uint8_t[]){0x30, 0x00}, 2));
    TEST_ASSERT_EQUAL_HEX16(0x6363, rc522_crc_a(NULL, 0)); /* the preset */
}

static void test_versions(void)
{
    static const uint8_t ok[] = {0x91, 0x92, 0x88, 0x12, 0xB2};
    for (size_t i = 0; i < sizeof ok; i++) {
        start(ok[i]);
        TEST_ASSERT_TRUE(fake_rc522_stats()->field);
        TEST_ASSERT_EQUAL_HEX8(ok[i], s_d.version);
    }
    uint8_t v = 0;
    fake_rc522_reset(0x00); /* nothing on the wires */
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, rc522_detect(&s_d, &v));
    fake_rc522_reset(0xFF);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, rc522_detect(&s_d, &v));
    fake_rc522_reset(0x37); /* something else */
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_SUPPORTED, rc522_detect(&s_d, &v));
    TEST_ASSERT_EQUAL_HEX8(0x37, v);
    TEST_ASSERT_FALSE(rc522_version_known(0x90));
    fake_rc522_reset(0x92);
    fake_rc522_fault(FAKE_RC522_BUS_ERROR, -1);
    TEST_ASSERT_EQUAL(STARK_ERR_IO, rc522_detect(&s_d, &v));
    TEST_ASSERT_GREATER_THAN(0, s_d.stats.bus_errors);
}

/* Detection leaves the field off; the field follows rc522_field(). */
static void test_detect_field_and_presence(void)
{
    fake_rc522_reset(0x92);
    uint8_t v = 0;
    TEST_ASSERT_EQUAL(STARK_OK, rc522_detect(&s_d, &v));
    TEST_ASSERT_FALSE(fake_rc522_stats()->field);
    TEST_ASSERT_EQUAL(STARK_OK, rc522_field(&s_d, true));
    TEST_ASSERT_TRUE(fake_rc522_stats()->field);
    fake_rc522_tag(&k_fake_catalog[NTAG213].tag);
    TEST_ASSERT_EQUAL(STARK_OK, rc522_field(&s_d, false));
    bool found = true;
    nfc_tag_t tag;
    activate(&found, &tag);
    TEST_ASSERT_FALSE(found); /* no field, no tag */
    TEST_ASSERT_EQUAL(STARK_OK, rc522_present(&s_d));
    fake_rc522_fault(FAKE_RC522_ABSENT, -1); /* unplugged */
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, rc522_present(&s_d));
    fake_rc522_fault(FAKE_RC522_NONE, 0);
    TEST_ASSERT_EQUAL(STARK_OK, rc522_present(&s_d));
}

static void assert_tag(const fake_tag_t *want, const nfc_tag_t *got)
{
    TEST_ASSERT_EQUAL(want->uid_len, got->uid_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want->uid, got->uid, want->uid_len);
    TEST_ASSERT_EQUAL_HEX16(want->atqa, got->atqa);
    TEST_ASSERT_EQUAL_HEX8(want->sak, got->sak);
}

/* One cascade level per 3 UID bytes beyond the first 4: SELECTs = levels. */
static void test_uid_sizes(void)
{
    static const struct {
        size_t entry;
        uint32_t levels;
    } k[] = {{CLASSIC_1K, 1}, {NTAG213, 2}, {ISO_DEP_10, 3}};
    for (size_t i = 0; i < sizeof k / sizeof k[0]; i++) {
        setUp();
        const fake_tag_t *t = &k_fake_catalog[k[i].entry].tag;
        fake_rc522_tag(t);
        bool found = false;
        nfc_tag_t tag;
        activate(&found, &tag);
        TEST_ASSERT_TRUE(found);
        assert_tag(t, &tag);
        TEST_ASSERT_EQUAL_UINT32(k[i].levels, fake_rc522_stats()->selects);
        TEST_ASSERT_EQUAL_UINT32(k[i].levels, fake_rc522_stats()->anticoll);
        TEST_ASSERT_EQUAL_UINT32(0, s_d.stats.collisions);
    }
}

static void test_no_tag(void)
{
    bool found = true;
    nfc_tag_t tag;
    activate(&found, &tag);
    TEST_ASSERT_FALSE(found);
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.no_answer);
    TEST_ASSERT_EQUAL_UINT32(1, fake_rc522_stats()->wupa);
    uint8_t out[16];
    size_t got = 0;
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND,
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x00}, 2, out, 16, &got));
}

/* Two tags: the first collision is resolved (bit taken as 1), one tag is selected. */
static void test_collision_resolved(void)
{
    fake_tag_t a = k_fake_catalog[CLASSIC_1K].tag;
    fake_tag_t b = a;
    a.uid[0] = 0x11;
    a.uid[1] = 0x00; /* differ first at bit 13 of CL1 (byte 1, bit 5): RxAlign 6 after it */
    b.uid[0] = 0x11;
    b.uid[1] = 0x20;
    fake_rc522_tag(&a);
    fake_rc522_second_tag(&b);
    bool found = false;
    nfc_tag_t tag;
    activate(&found, &tag);
    TEST_ASSERT_TRUE(found);
    assert_tag(&b, &tag); /* the colliding bit taken as 1 */
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.collisions);
    TEST_ASSERT_EQUAL_UINT32(2, fake_rc522_stats()->anticoll);
    uint8_t out[16];
    size_t got = 0;
    /* The selected Classic answers (a NAK to READ), the other one stays silent. */
    TEST_ASSERT_EQUAL(STARK_ERR_IO,
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x00}, 2, out, 16, &got));
    TEST_ASSERT_EQUAL_UINT32(0, s_d.stats.protocol_errors); /* one reply, no collision */
    /* Two 7-byte tags that differ only in the second cascade level. */
    setUp();
    fake_tag_t c = k_fake_catalog[NTAG213].tag;
    fake_tag_t e = c;
    e.uid[6] = (uint8_t)(c.uid[6] ^ 0x80u); /* the last bit of CL2's UID part */
    fake_rc522_tag(&c);
    fake_rc522_second_tag(&e);
    activate(&found, &tag);
    TEST_ASSERT_TRUE(found);
    assert_tag((c.uid[6] & 0x80u) != 0 ? &c : &e, &tag);
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.collisions);
}

static void test_halt_and_wake(void)
{
    fake_rc522_tag(&k_fake_catalog[NTAG213].tag);
    bool found = false;
    nfc_tag_t tag;
    activate(&found, &tag);
    TEST_ASSERT_TRUE(found);
    rc522_halt(&s_d);
    TEST_ASSERT_EQUAL_UINT32(1, fake_rc522_stats()->hlta);
    uint8_t out[16];
    size_t got = 0;
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, /* a halted tag says nothing */
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x00}, 2, out, 16, &got));
    activate(&found, &tag); /* WUPA wakes it */
    TEST_ASSERT_TRUE(found);
    TEST_ASSERT_EQUAL(STARK_OK,
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x00}, 2, out, 16, &got));
    TEST_ASSERT_EQUAL(16, got);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_fake_catalog[NTAG213].tag.mem, out, 16);
}

static void test_ack_and_nak(void)
{
    fake_rc522_tag(&k_fake_catalog[NTAG213].tag);
    bool found = false;
    nfc_tag_t tag;
    activate(&found, &tag);
    uint8_t out[16];
    size_t got = 99;
    static const uint8_t write[] = {0xA2, 0x04, 0x01, 0x02, 0x03, 0x04};
    TEST_ASSERT_EQUAL(STARK_OK, rc522_exchange(&s_d, write, sizeof write, out, 0, &got));
    TEST_ASSERT_EQUAL(0, got); /* the 4-bit ACK */
    TEST_ASSERT_EQUAL_HEX8_ARRAY(write + 2, &fake_rc522_current_tag()->mem[16], 4);
    TEST_ASSERT_EQUAL(STARK_OK, rc522_exchange(&s_d, (const uint8_t[]){0x60}, 1, out, 8, &got));
    TEST_ASSERT_EQUAL(8, got);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_fake_catalog[NTAG213].tag.version, out, 8);
    /* An Ultralight has no GET_VERSION: a NAK. */
    setUp();
    fake_rc522_tag(&k_fake_catalog[ULTRALIGHT].tag);
    activate(&found, &tag);
    TEST_ASSERT_EQUAL(STARK_ERR_IO, rc522_exchange(&s_d, (const uint8_t[]){0x60}, 1, out, 8, &got));
    /* A MIFARE Classic refuses an unauthenticated READ. */
    setUp();
    fake_rc522_tag(&k_fake_catalog[CLASSIC_1K].tag);
    activate(&found, &tag);
    TEST_ASSERT_EQUAL(STARK_ERR_IO,
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x04}, 2, out, 16, &got));
    /* A reply longer than asked for is refused. */
    setUp();
    fake_rc522_tag(&k_fake_catalog[NTAG213].tag);
    activate(&found, &tag);
    TEST_ASSERT_EQUAL(STARK_ERR_IO,
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x00}, 2, out, 8, &got));
    uint8_t big[RC522_FRAME_MAX];
    memset(big, 0, sizeof big);
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, rc522_exchange(&s_d, big, sizeof big, out, 16, &got));
}

static void test_crc_error(void)
{
    fake_rc522_tag(&k_fake_catalog[NTAG213].tag);
    bool found = false;
    nfc_tag_t tag;
    activate(&found, &tag);
    uint8_t out[16];
    size_t got = 0;
    fake_rc522_fault(FAKE_RC522_BAD_CRC, 1);
    TEST_ASSERT_EQUAL(STARK_ERR_IO,
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x00}, 2, out, 16, &got));
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.crc_errors);
    TEST_ASSERT_EQUAL(STARK_OK,
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x00}, 2, out, 16, &got));
    /* A corrupt SAK: the activation sees no tag, without an error. */
    fake_rc522_fault(FAKE_RC522_BAD_CRC, 1);
    activate(&found, &tag);
    TEST_ASSERT_FALSE(found);
    TEST_ASSERT_EQUAL_UINT32(2, s_d.stats.crc_errors);
    activate(&found, &tag);
    TEST_ASSERT_TRUE(found);
    /* Parity: the chip's own error report. */
    fake_rc522_fault(FAKE_RC522_PARITY, 1);
    TEST_ASSERT_EQUAL(STARK_ERR_IO,
                      rc522_exchange(&s_d, (const uint8_t[]){0x30, 0x00}, 2, out, 16, &got));
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.protocol_errors);
}

/* The chip never finishes: a chip timeout (not "no tag"), after the deadline. */
static void test_chip_timeout(void)
{
    fake_rc522_tag(&k_fake_catalog[NTAG213].tag);
    fake_rc522_fault(FAKE_RC522_STUCK, 1);
    bool found = false;
    nfc_tag_t tag;
    uint32_t t0 = s_now;
    TEST_ASSERT_EQUAL(STARK_ERR_TIMEOUT, rc522_activate(&s_d, &found, &tag));
    TEST_ASSERT_FALSE(found);
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.chip_timeouts);
    TEST_ASSERT_GREATER_OR_EQUAL(RC522_CHIP_TIMEOUT_MS, s_now - t0);
    activate(&found, &tag); /* the next frame is clean */
    TEST_ASSERT_TRUE(found);
    fake_rc522_fault(FAKE_RC522_BUS_ERROR, 1);
    TEST_ASSERT_EQUAL(STARK_ERR_IO, rc522_activate(&s_d, &found, &tag));
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.bus_errors);
    /* Unplugged mid-poll: all zeros never finish, all ones are nonsense; both are chip
     * errors (they count towards a lost module), never "no tag". */
    fake_rc522_fault(FAKE_RC522_ABSENT, -1);
    TEST_ASSERT_EQUAL(STARK_ERR_TIMEOUT, rc522_activate(&s_d, &found, &tag));
    fake_rc522_fault(FAKE_RC522_FLOATING, -1);
    TEST_ASSERT_EQUAL(STARK_ERR_TIMEOUT, rc522_activate(&s_d, &found, &tag));
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, rc522_present(&s_d));
    TEST_ASSERT_EQUAL_UINT32(3, s_d.stats.chip_timeouts);
    fake_rc522_fault(FAKE_RC522_NONE, 0);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc_a_annex_b);
    RUN_TEST(test_versions);
    RUN_TEST(test_detect_field_and_presence);
    RUN_TEST(test_uid_sizes);
    RUN_TEST(test_no_tag);
    RUN_TEST(test_collision_resolved);
    RUN_TEST(test_halt_and_wake);
    RUN_TEST(test_ack_and_nak);
    RUN_TEST(test_crc_error);
    RUN_TEST(test_chip_timeout);
    return UNITY_END();
}
