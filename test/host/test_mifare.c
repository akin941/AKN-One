/*
 * test_mifare.c — MIFARE Classic pure core (AKN-0013, ADR-0054): geometry (Mini/1K/4K),
 * access-bit decoding and permission tables, command codec byte vectors, the default key
 * dictionary, the dictionary auth/dump flow against the fake MFRC522's Classic card,
 * trailer-write gating, card removal and timeouts, dump text/name helpers, and the
 * driver-to-transport register transaction boundaries (MFAuthent FIFO burst, CRC_A READ
 * and two-phase WRITE bursts). No software Crypto1 exists here: the chip does it.
 */
#include <string.h>
#include "fake_rc522.h"
#include "mifare.h"
#include "rc522.h"
#include "unity.h"

static uint32_t s_now;
static rc522_t s_d;
static rc522_auth_result_t s_res;

/* Recording wrapper around the fake registers: proves what the driver sends across the
 * io seam (one FIFO burst per frame, the MFAuthent command write, READ/WRITE frames). */
typedef struct {
    size_t writes;
    size_t reads;
    size_t fifo_w_bursts;
    size_t last_fifo_w_len;
    size_t max_fifo_w_len;
    size_t fifo_r_bursts;
    size_t max_fifo_r_len;
    uint8_t last_cmd;
    bool saw_mfauthent;
    bool last_bit_framing_start;
} rec_t;

static rec_t s_rec;

static akn_err_t rec_write(void *ctx, uint8_t reg, const uint8_t *buf, size_t len)
{
    (void)ctx;
    s_rec.writes++;
    if (reg == RC522_REG_FIFO_DATA) {
        s_rec.fifo_w_bursts++;
        s_rec.last_fifo_w_len = len;
        if (len > s_rec.max_fifo_w_len) {
            s_rec.max_fifo_w_len = len;
        }
    }
    if (reg == RC522_REG_COMMAND && len == 1) {
        s_rec.last_cmd = buf[0] & 0x0Fu;
        if (s_rec.last_cmd == RC522_CMD_MFAUTHENT) {
            s_rec.saw_mfauthent = true;
        }
    }
    if (reg == RC522_REG_BIT_FRAMING && len == 1) {
        s_rec.last_bit_framing_start = (buf[0] & RC522_START_SEND) != 0;
    }
    return fake_rc522_write(reg, buf, len);
}

static akn_err_t rec_read(void *ctx, uint8_t reg, uint8_t *buf, size_t len)
{
    (void)ctx;
    s_rec.reads++;
    if (reg == RC522_REG_FIFO_DATA) {
        s_rec.fifo_r_bursts++;
        if (len > s_rec.max_fifo_r_len) {
            s_rec.max_fifo_r_len = len;
        }
    }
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

static const rc522_io_t k_io = {rec_write, rec_read, io_now, io_delay, NULL};

static fake_tag_t classic_tag(uint8_t sak)
{
    fake_tag_t t;
    memset(&t, 0, sizeof t);
    static const uint8_t uid[4] = {0xDE, 0xAD, 0xBE, 0xEF};
    memcpy(t.uid, uid, sizeof uid);
    t.uid_len = sizeof uid;
    t.atqa = 0x0004;
    t.sak = sak;
    t.type2 = false;
    return t;
}

static void place_classic(uint8_t sak)
{
    fake_tag_t t = classic_tag(sak);
    fake_rc522_tag(&t);
}

static nfc_tag_t bound_tag(uint8_t sak, nfc_tech_t tech)
{
    nfc_tag_t t;
    memset(&t, 0, sizeof t);
    fake_tag_t f = classic_tag(sak);
    memcpy(t.uid, f.uid, f.uid_len);
    t.uid_len = f.uid_len;
    t.atqa = f.atqa;
    t.sak = f.sak;
    t.tech = tech;
    return t;
}

static void start(void)
{
    s_now = 0;
    memset(&s_rec, 0, sizeof s_rec);
    fake_rc522_reset(0x92);
    rc522_bind(&s_d, &k_io);
    uint8_t v = 0;
    TEST_ASSERT_EQUAL(AKN_OK, rc522_detect(&s_d, &v));
    TEST_ASSERT_EQUAL(AKN_OK, rc522_field(&s_d, true));
}

static void activate(void)
{
    bool found = false;
    nfc_tag_t tag;
    TEST_ASSERT_EQUAL(AKN_OK, rc522_activate(&s_d, &found, &tag));
    TEST_ASSERT_TRUE(found);
}

void setUp(void)
{
    start();
}

void tearDown(void)
{}

/* ---- geometry ------------------------------------------------------------ */

static void test_geometry(void)
{
    TEST_ASSERT_EQUAL(20, mifare_block_count(NFC_TECH_CLASSIC_MINI));
    TEST_ASSERT_EQUAL(64, mifare_block_count(NFC_TECH_CLASSIC_1K));
    TEST_ASSERT_EQUAL(256, mifare_block_count(NFC_TECH_CLASSIC_4K));
    TEST_ASSERT_EQUAL(0, mifare_block_count(NFC_TECH_NTAG213));
    TEST_ASSERT_TRUE(mifare_tech_is_classic(NFC_TECH_CLASSIC_1K));
    TEST_ASSERT_FALSE(mifare_tech_is_classic(NFC_TECH_NTAG213));

    /* 1K: 16 sectors x 4 blocks, every fourth block is a trailer. */
    TEST_ASSERT_EQUAL(5, mifare_sector_count(NFC_TECH_CLASSIC_MINI));
    TEST_ASSERT_EQUAL(16, mifare_sector_count(NFC_TECH_CLASSIC_1K));
    TEST_ASSERT_EQUAL(40, mifare_sector_count(NFC_TECH_CLASSIC_4K));
    for (unsigned b = 0; b < 64; b++) {
        TEST_ASSERT_EQUAL(b / 4u, mifare_block_sector(NFC_TECH_CLASSIC_1K, (uint8_t)b));
        TEST_ASSERT_EQUAL(b % 4u == 3u, mifare_block_is_trailer(NFC_TECH_CLASSIC_1K, (uint8_t)b));
    }
    TEST_ASSERT_TRUE(mifare_block_is_trailer(NFC_TECH_CLASSIC_MINI, 19));
    TEST_ASSERT_FALSE(mifare_block_valid(NFC_TECH_CLASSIC_1K, 64));
    TEST_ASSERT_FALSE(mifare_block_valid(NFC_TECH_CLASSIC_MINI, 20));
    TEST_ASSERT_EQUAL(MIFARE_SECTOR_NONE, mifare_block_sector(NFC_TECH_CLASSIC_1K, 64));

    /* 4K: sectors 0..31 have 4 blocks (0..127), sectors 32..39 have 16 (128..255). */
    TEST_ASSERT_EQUAL(31, mifare_block_sector(NFC_TECH_CLASSIC_4K, 127));
    TEST_ASSERT_TRUE(mifare_block_is_trailer(NFC_TECH_CLASSIC_4K, 127));
    TEST_ASSERT_EQUAL(32, mifare_block_sector(NFC_TECH_CLASSIC_4K, 128));
    TEST_ASSERT_EQUAL(128, mifare_sector_first_block(NFC_TECH_CLASSIC_4K, 32));
    TEST_ASSERT_EQUAL(16, mifare_sector_blocks(NFC_TECH_CLASSIC_4K, 32));
    TEST_ASSERT_EQUAL(39, mifare_block_sector(NFC_TECH_CLASSIC_4K, 255));
    TEST_ASSERT_TRUE(mifare_block_is_trailer(NFC_TECH_CLASSIC_4K, 143));
    TEST_ASSERT_TRUE(mifare_block_is_trailer(NFC_TECH_CLASSIC_4K, 255));
    TEST_ASSERT_FALSE(mifare_block_is_trailer(NFC_TECH_CLASSIC_4K, 142));
    TEST_ASSERT_EQUAL(240, mifare_sector_first_block(NFC_TECH_CLASSIC_4K, 39));

    /* Access-condition groups: 4-block sectors per block; 16-block sectors 5/5/5/1. */
    uint8_t g = 0;
    TEST_ASSERT_TRUE(mifare_block_group(NFC_TECH_CLASSIC_1K, 3, &g));
    TEST_ASSERT_EQUAL(3, g);
    TEST_ASSERT_TRUE(mifare_block_group(NFC_TECH_CLASSIC_4K, 128 + 4, &g));
    TEST_ASSERT_EQUAL(0, g);
    TEST_ASSERT_TRUE(mifare_block_group(NFC_TECH_CLASSIC_4K, 128 + 5, &g));
    TEST_ASSERT_EQUAL(1, g);
    TEST_ASSERT_TRUE(mifare_block_group(NFC_TECH_CLASSIC_4K, 128 + 10, &g));
    TEST_ASSERT_EQUAL(2, g);
    TEST_ASSERT_TRUE(mifare_block_group(NFC_TECH_CLASSIC_4K, 128 + 14, &g));
    TEST_ASSERT_EQUAL(2, g);
    TEST_ASSERT_TRUE(mifare_block_group(NFC_TECH_CLASSIC_4K, 128 + 15, &g));
    TEST_ASSERT_EQUAL(3, g);
    TEST_ASSERT_FALSE(mifare_block_group(NFC_TECH_CLASSIC_1K, 64, &g));
}

/* ---- access bits --------------------------------------------------------- */

static void test_access_bits(void)
{
    /* Factory transport configuration: FF 07 80 -> data blocks 000, trailer 001. */
    uint8_t trailer[16] = {0};
    memset(trailer, 0xFF, 6);
    trailer[6] = 0xFF;
    trailer[7] = 0x07;
    trailer[8] = 0x80;
    trailer[9] = 0x69;
    memset(trailer + 10, 0xFF, 6);
    mifare_access_t a;
    TEST_ASSERT_TRUE(mifare_access_decode(trailer, &a));
    TEST_ASSERT_TRUE(a.valid);
    TEST_ASSERT_EQUAL(0, a.cond[0]);
    TEST_ASSERT_EQUAL(0, a.cond[1]);
    TEST_ASSERT_EQUAL(0, a.cond[2]);
    TEST_ASSERT_EQUAL(1, a.cond[3]);

    /* A single flipped redundant bit invalidates the trailer. */
    trailer[7] ^= 0x20; /* C1_1 copy */
    TEST_ASSERT_FALSE(mifare_access_decode(trailer, &a));
    TEST_ASSERT_FALSE(a.valid);

    /* Data-block conditions (C1C2C3): 000 AB/AB, 010 read AB write none, 100 write B,
     * 011 read B write B, 111 none/none. */
    TEST_ASSERT_EQUAL(MIFARE_KEYS_AB, mifare_data_read_keys(0));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_AB, mifare_data_write_keys(0));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_AB, mifare_data_read_keys(2));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_data_write_keys(2));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_AB, mifare_data_read_keys(4));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_B, mifare_data_write_keys(4));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_B, mifare_data_read_keys(3));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_B, mifare_data_write_keys(3));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_data_read_keys(7));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_data_write_keys(7));

    /* Sector-trailer permissions: Key A is never readable; access bytes only in 001/011. */
    TEST_ASSERT_EQUAL(MIFARE_KEYS_A, mifare_trailer_key_a_write_keys(0));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_trailer_access_write_keys(0));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_A, mifare_trailer_key_b_read_keys(0));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_A, mifare_trailer_key_b_write_keys(0));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_A, mifare_trailer_key_a_write_keys(1));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_A, mifare_trailer_access_write_keys(1));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_B, mifare_trailer_key_a_write_keys(3));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_B, mifare_trailer_access_write_keys(3));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_trailer_key_b_read_keys(3));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_B, mifare_trailer_key_b_write_keys(3));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_B, mifare_trailer_key_a_write_keys(4));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_trailer_access_write_keys(4));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_trailer_access_write_keys(7));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_trailer_key_a_write_keys(5));
    TEST_ASSERT_EQUAL(MIFARE_KEYS_NONE, mifare_trailer_key_b_write_keys(5));
}

/* ---- codec and dictionary ------------------------------------------------ */

static void test_codec_and_dictionary(void)
{
    uint8_t f[8];
    static const uint8_t key_a[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    mifare_auth_frame(false, 4, key_a, f);
    static const uint8_t want_a[8] = {0x60, 0x04, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want_a, f, sizeof f);
    static const uint8_t key_b[6] = {0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5};
    mifare_auth_frame(true, 3, key_b, f);
    static const uint8_t want_b[8] = {0x61, 0x03, 0xA0, 0xA1, 0xA2, 0xA3, 0xA4, 0xA5};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(want_b, f, sizeof f);
    uint8_t c[2];
    mifare_read_command(4, c);
    TEST_ASSERT_EQUAL_HEX8(0x30, c[0]);
    TEST_ASSERT_EQUAL_HEX8(0x04, c[1]);
    mifare_write_command(7, c);
    TEST_ASSERT_EQUAL_HEX8(0xA0, c[0]);
    TEST_ASSERT_EQUAL_HEX8(0x07, c[1]);
    mifare_halt_command(c);
    TEST_ASSERT_EQUAL_HEX8(0x50, c[0]);
    TEST_ASSERT_EQUAL_HEX8(0x00, c[1]);

    size_t n = 0;
    const mifare_key_t *keys = mifare_default_keys(&n);
    TEST_ASSERT_GREATER_OR_EQUAL(10, n);
    TEST_ASSERT_EQUAL_STRING("factory FFFF", keys[0].name);
    static const uint8_t ff[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    TEST_ASSERT_EQUAL_HEX8_ARRAY(ff, keys[0].key, 6);
    bool saw_a0 = false;
    for (size_t i = 0; i < n; i++) {
        if (memcmp(keys[i].key, key_b, 6) == 0) {
            saw_a0 = true;
        }
    }
    TEST_ASSERT_TRUE(saw_a0);
}

/* ---- driver auth / read / write through the fake ------------------------- */

static void test_auth_success_failure_and_no_answer(void)
{
    place_classic(0x08);
    activate();
    static const uint8_t wrong[6] = {1, 2, 3, 4, 5, 6};
    static const uint8_t good[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    TEST_ASSERT_EQUAL(AKN_OK, rc522_authenticate(&s_d, 4, false, wrong, &s_res));
    TEST_ASSERT_EQUAL(RC522_AUTH_FAILED, s_res);
    TEST_ASSERT_EQUAL(1, s_d.stats.auth_failed);
    TEST_ASSERT_FALSE(rc522_crypto_on(&s_d));
    /* The failed auth put the tag in IDLE; select again and authenticate. */
    activate();
    TEST_ASSERT_EQUAL(AKN_OK, rc522_authenticate(&s_d, 4, true, good, &s_res));
    TEST_ASSERT_EQUAL(RC522_AUTH_OK, s_res);
    TEST_ASSERT_TRUE(rc522_crypto_on(&s_d));
    rc522_deauthenticate(&s_d);
    TEST_ASSERT_FALSE(rc522_crypto_on(&s_d));
    /* Card removed: no answer is distinct from a rejected key. */
    fake_rc522_tag(NULL);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND,
                      rc522_authenticate(&s_d, 4, false, good, &s_res));
    TEST_ASSERT_EQUAL(RC522_AUTH_NO_ANSWER, s_res);
    /* Chip stuck: timeout, not "wrong key". */
    place_classic(0x08);
    activate();
    fake_rc522_fault(FAKE_RC522_STUCK, 1);
    TEST_ASSERT_EQUAL(AKN_ERR_TIMEOUT,
                      rc522_authenticate(&s_d, 4, false, good, &s_res));
    TEST_ASSERT_EQUAL(RC522_AUTH_ERROR, s_res);
    TEST_ASSERT_EQUAL_UINT32(1, s_d.stats.chip_timeouts);
    /* NULL arguments. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      rc522_authenticate(&s_d, 0, false, NULL, &s_res));
}

static void test_dictionary_auth_and_block_io(void)
{
    place_classic(0x08);
    activate();
    /* Sector 1: Key A is unknown, Key B is the dictionary's zero key (index 3). */
    static const uint8_t unknown[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0x66};
    static const uint8_t zeroes[6] = {0x00, 0x00, 0x00, 0x00, 0x00, 0x00};
    fake_rc522_classic_set_key(1, false, unknown);
    fake_rc522_classic_set_key(1, true, zeroes);
    /* Sector 2: neither key is in the dictionary. */
    fake_rc522_classic_set_key(2, false, unknown);
    fake_rc522_classic_set_key(2, true, unknown);

    nfc_tag_t tag = bound_tag(0x08, NFC_TECH_CLASSIC_1K);
    mifare_session_t s;
    mifare_session_init(&s, &tag);
    TEST_ASSERT_EQUAL(AKN_OK, mifare_auth_sector(&s_d, &s, 0));
    TEST_ASSERT_EQUAL(MIFARE_KEY_A, s.kind[0]);
    TEST_ASSERT_EQUAL(0, s.index[0]);

    TEST_ASSERT_EQUAL(AKN_OK, mifare_auth_sector(&s_d, &s, 1));
    TEST_ASSERT_EQUAL(MIFARE_KEY_B, s.kind[1]);
    TEST_ASSERT_EQUAL(3, s.index[1]);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(zeroes, s.key[1], 6);

    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, mifare_auth_sector(&s_d, &s, 2));
    TEST_ASSERT_GREATER_OR_EQUAL(2, fake_rc522_stats()->mfauthent_fail);
    /* The card was re-selected after the failures and still answers. */
    bool found = false;
    nfc_tag_t again;
    TEST_ASSERT_EQUAL(AKN_OK, rc522_activate(&s_d, &found, &again));
    TEST_ASSERT_TRUE(found);

    /* Read block 4 (sector 1) — the fake holds its block*16+byte pattern. */
    uint8_t data[16];
    TEST_ASSERT_EQUAL(AKN_OK, mifare_read_block(&s_d, &s, 4, data));
    for (unsigned j = 0; j < 16; j++) {
        TEST_ASSERT_EQUAL_HEX8((uint8_t)((4u * 16u + j) & 0xFFu), data[j]);
    }
    /* Write a data block and read it back. */
    uint8_t newdata[16];
    memset(newdata, 0x5A, sizeof newdata);
    TEST_ASSERT_EQUAL(AKN_OK, mifare_write_block(&s_d, &s, 5, newdata, false));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(newdata, fake_rc522_classic_block(5), 16);
    TEST_ASSERT_EQUAL(AKN_OK, mifare_read_block(&s_d, &s, 5, data));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(newdata, data, 16);
    TEST_ASSERT_EQUAL_UINT32(1, fake_rc522_stats()->classic_writes);
    TEST_ASSERT_EQUAL_UINT32(2, fake_rc522_stats()->classic_reads);
    /* Invalid block / wrong technology. */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_read_block(&s_d, &s, 64, data));
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG,
                      mifare_write_block(&s_d, &s, 64, newdata, false));
    nfc_tag_t t2 = bound_tag(0x00, NFC_TECH_NTAG213);
    mifare_session_t s2;
    mifare_session_init(&s2, &t2);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, mifare_read_block(&s_d, &s2, 0, data));
}

static void test_trailer_write_gate(void)
{
    place_classic(0x08);
    activate();
    nfc_tag_t tag = bound_tag(0x08, NFC_TECH_CLASSIC_1K);
    mifare_session_t s;
    mifare_session_init(&s, &tag);
    uint8_t trailer[16];
    memset(trailer, 0x33, sizeof trailer);
    /* Block 7 is sector 1's trailer: refused unless armed. */
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, mifare_write_block(&s_d, &s, 7, trailer, false));
    TEST_ASSERT_EQUAL_UINT32(0, fake_rc522_stats()->classic_writes);
    TEST_ASSERT_EQUAL_UINT32(0, fake_rc522_stats()->mfauthent_ok);
    /* Armed: allowed after dictionary auth of the sector. */
    TEST_ASSERT_EQUAL(AKN_OK, mifare_write_block(&s_d, &s, 7, trailer, true));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(trailer, fake_rc522_classic_block(7), 16);
    TEST_ASSERT_EQUAL_UINT32(1, fake_rc522_stats()->classic_writes);
    /* 4K trailer at the end of a 16-block sector (block 143, sector 32). */
    start();
    place_classic(0x18);
    activate();
    nfc_tag_t tag4k = bound_tag(0x18, NFC_TECH_CLASSIC_4K);
    mifare_session_t s4k;
    mifare_session_init(&s4k, &tag4k);
    uint8_t d[16];
    TEST_ASSERT_EQUAL(AKN_OK, mifare_read_block(&s_d, &s4k, 128, d));
    TEST_ASSERT_EQUAL_HEX8((uint8_t)((128u * 16u) & 0xFFu), d[0]);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, mifare_write_block(&s_d, &s4k, 143, d, false));
    TEST_ASSERT_EQUAL(AKN_OK, mifare_write_block(&s_d, &s4k, 143, d, true));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(d, fake_rc522_classic_block(143), 16);
}

static void test_dump_flow_and_failures(void)
{
    place_classic(0x08);
    activate();
    static const uint8_t unknown[6] = {0x77, 0x66, 0x55, 0x44, 0x33, 0x22};
    for (uint8_t sec = 1; sec < 16; sec++) {
        fake_rc522_classic_set_key(sec, false, unknown);
        fake_rc522_classic_set_key(sec, true, unknown);
    }
    nfc_tag_t tag = bound_tag(0x08, NFC_TECH_CLASSIC_1K);
    static mifare_dump_t dump;
    TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_card(&s_d, &tag, &dump));
    TEST_ASSERT_EQUAL(1, dump.sectors_authed);
    TEST_ASSERT_EQUAL(15, dump.sectors_failed);
    TEST_ASSERT_EQUAL(4, dump.blocks_read);
    TEST_ASSERT_EQUAL(64, dump.n_blocks);
    TEST_ASSERT_EQUAL(MIFARE_KEY_A, dump.sector_kind[0]);
    TEST_ASSERT_EQUAL(0, dump.sector_index[0]);
    for (unsigned b = 0; b < 4; b++) {
        for (unsigned j = 0; j < 16; j++) {
            TEST_ASSERT_EQUAL_HEX8((uint8_t)((b * 16u + j) & 0xFFu), dump.mem[b][j]);
        }
    }
    TEST_ASSERT_EQUAL_UINT32(0, dump.mem[4][0]); /* unopened sector stays empty */

    /* Dump text and capture name: metadata (date, found keys, per-sector status) included. */
    dump.uptime_s = 1234;
    static char text[8192];
    size_t cursor = 0;
    size_t n = 0;
    while ((n = mifare_dump_format(&dump, &cursor, text + n, sizeof text - n)) > 0) {
        /* keep appending */
    }
    TEST_ASSERT_TRUE(strstr(text, "akn-mifare 2\n") == text);
    TEST_ASSERT_NOT_NULL(strstr(text, "uid DEADBEEF\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "atqa 0004\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "sak 08\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "tech CLASSIC_1K\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "blocks 64\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "sectors 16\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "date uptime 1234s\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "keys 1\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "failed 15\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "sector 0 key A 0 FFFFFFFFFFFF ok\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "sector 1 key - 255 000000000000 fail\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "block 0 000102030405060708090A0B0C0D0E0F\n"));
    TEST_ASSERT_NOT_NULL(strstr(text, "block 63 "));

    /* The saved text parses back strictly and reproduces the dump byte for byte. */
    static mifare_dump_t parsed;
    TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_parse(text, strlen(text), &parsed));
    TEST_ASSERT_EQUAL_MEMORY(&dump.tag, &parsed.tag, sizeof dump.tag);
    TEST_ASSERT_EQUAL(dump.n_blocks, parsed.n_blocks);
    TEST_ASSERT_EQUAL(dump.uptime_s, parsed.uptime_s);
    TEST_ASSERT_EQUAL(dump.sectors_authed, parsed.sectors_authed);
    TEST_ASSERT_EQUAL(dump.sectors_failed, parsed.sectors_failed);
    TEST_ASSERT_EQUAL(dump.blocks_read, parsed.blocks_read);
    TEST_ASSERT_EQUAL(MIFARE_KEY_A, parsed.sector_kind[0]);
    TEST_ASSERT_EQUAL(dump.sector_index[0], parsed.sector_index[0]);
    TEST_ASSERT_EQUAL(1, parsed.sector_ok[0]);
    TEST_ASSERT_EQUAL(0, parsed.sector_ok[1]);
    TEST_ASSERT_EQUAL_HEX8(0xFF, parsed.sector_index[1]);
    TEST_ASSERT_EQUAL_MEMORY(dump.mem, parsed.mem, sizeof dump.mem);

    /* Chunked feed (one byte at a time) gives the same result. */
    {
        mifare_dump_parser_t p;
        mifare_dump_parse_init(&p, &parsed);
        for (size_t i = 0; i < strlen(text); i++) {
            TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_parse_feed(&p, text + i, 1));
        }
        TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_parse_finish(&p));
        TEST_ASSERT_EQUAL(dump.uptime_s, parsed.uptime_s);
    }

    /* A final newline is optional. */
    TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_parse(text, strlen(text) - 1, &parsed));
    uint32_t highest = 7;
    TEST_ASSERT_TRUE(mifare_dump_name_scan(&highest, "mf_0042.mfd"));
    TEST_ASSERT_EQUAL_UINT32(42, highest);
    TEST_ASSERT_FALSE(mifare_dump_name_scan(&highest, "mf_42.mfd"));
    char name[16];
    TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_name_next(42, name, sizeof name));
    TEST_ASSERT_EQUAL_STRING("mf_0043.mfd", name);

    /* Card removal mid-dump: abort with NOT_FOUND, partial counters stay truthful. */
    start();
    place_classic(0x08);
    activate();
    fake_rc522_vanish_after(1);
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_FOUND, mifare_dump_card(&s_d, &tag, &dump));
    TEST_ASSERT_LESS_THAN(4, dump.blocks_read);
    TEST_ASSERT_EQUAL_UINT32(0, fake_rc522_stats()->classic_writes);

    /* Chip timeout mid-dump: abort with TIMEOUT. */
    start();
    place_classic(0x08);
    activate();
    fake_rc522_fault(FAKE_RC522_STUCK, 1);
    TEST_ASSERT_EQUAL(AKN_ERR_TIMEOUT, mifare_dump_card(&s_d, &tag, &dump));
}

/* The strict parser accepts only well-formed akn-mifare 2 text: wrong version, bad
 * geometry, malformed lines, dictionary mismatches, metadata mismatches, trailing data. */
static void test_dump_parser_rejects_malformed(void)
{
    nfc_tag_t tag = bound_tag(0x08, NFC_TECH_CLASSIC_1K);
    static mifare_dump_t d;
    mifare_dump_init(&d, &tag);
    d.sectors_failed = mifare_sector_count(tag.tech); /* every sector unopened -> fail lines */
    d.uptime_s = 5;
    static char good[8192];
    size_t cursor = 0;
    size_t n = 0;
    while ((n = mifare_dump_format(&d, &cursor, good + n, sizeof good - n)) > 0) {
    }
    size_t len = strlen(good);
    static mifare_dump_t out;
    TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_parse(good, len, &out));
    TEST_ASSERT_EQUAL(0, out.sectors_authed);
    TEST_ASSERT_EQUAL(16, out.sectors_failed);
    TEST_ASSERT_EQUAL(5, out.uptime_s);

    static char bad[8300];
    memcpy(bad, good, len + 1);
    bad[11] = '1'; /* akn-mifare 1 */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(bad, len, &out));

    memcpy(bad, good, len + 1);
    char *p = strstr(bad, "date uptime 5s");
    TEST_ASSERT_NOT_NULL(p);
    p[12] = 'x';
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(bad, len, &out));

    memcpy(bad, good, len + 1);
    p = strstr(bad, "key -");
    TEST_ASSERT_NOT_NULL(p);
    p[4] = 'A'; /* kind A with index 255 and zero key */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(bad, len, &out));

    memcpy(bad, good, len + 1);
    p = strstr(bad, "block 1 ");
    TEST_ASSERT_NOT_NULL(p);
    p[6] = '2'; /* wrong block order */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(bad, len, &out));

    memcpy(bad, good, len + 1);
    p = strstr(bad, "keys 0\n");
    TEST_ASSERT_NOT_NULL(p);
    p[5] = '1'; /* metadata says one key, lines say none */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(bad, len, &out));

    memcpy(bad, good, len + 1);
    p = strstr(bad, "uid DEADBEEF");
    TEST_ASSERT_NOT_NULL(p);
    p[4] = 'd'; /* lowercase hex */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(bad, len, &out));

    memcpy(bad, good, len + 1);
    p = strchr(bad, '\n');
    TEST_ASSERT_NOT_NULL(p);
    *p = '\r'; /* CRLF line ending */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(bad, len, &out));

    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(good, len - 5, &out)); /* truncated */
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(good, 0, &out));
    TEST_ASSERT_EQUAL(AKN_OK, mifare_dump_parse(good, len - 1,
                                               &out)); /* final newline is optional */
    snprintf(bad, sizeof bad, "%sextra\n", good);
    TEST_ASSERT_EQUAL(AKN_ERR_INVALID_ARG, mifare_dump_parse(bad, strlen(bad), &out));
}

/* ---- SPI/register transaction boundaries --------------------------------- */

static void test_register_transaction_boundaries(void)
{
    place_classic(0x08);
    activate();
    static const uint8_t key[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    memset(&s_rec, 0, sizeof s_rec);
    TEST_ASSERT_EQUAL(AKN_OK, rc522_authenticate(&s_d, 4, false, key, &s_res));
    TEST_ASSERT_EQUAL(RC522_AUTH_OK, s_res);
    /* MFAuthent: one 8-byte FIFO burst, then the 0x0E CommandReg write. */
    TEST_ASSERT_TRUE(s_rec.saw_mfauthent);
    TEST_ASSERT_EQUAL_UINT32(1, fake_rc522_stats()->mfauthent);
    TEST_ASSERT_EQUAL(8, s_rec.last_fifo_w_len);
    TEST_ASSERT_EQUAL(8, s_rec.max_fifo_w_len);

    memset(&s_rec, 0, sizeof s_rec);
    uint8_t out[16];
    TEST_ASSERT_EQUAL(AKN_OK, rc522_read_block(&s_d, 4, out));
    /* READ: one 4-byte FIFO burst (0x30, block, CRC_A), a 18-byte FIFO reply read. */
    TEST_ASSERT_EQUAL(4, s_rec.max_fifo_w_len);
    TEST_ASSERT_EQUAL(18, s_rec.max_fifo_r_len);
    TEST_ASSERT_EQUAL_UINT32(1, s_rec.fifo_w_bursts);

    memset(&s_rec, 0, sizeof s_rec);
    uint8_t data[16];
    memset(data, 0x42, sizeof data);
    TEST_ASSERT_EQUAL(AKN_OK, rc522_write_block(&s_d, 5, data));
    /* WRITE: 4-byte command frame burst, then 18-byte data frame burst. */
    TEST_ASSERT_EQUAL(2, s_rec.fifo_w_bursts);
    TEST_ASSERT_EQUAL(18, s_rec.max_fifo_w_len);
    TEST_ASSERT_TRUE(s_rec.last_bit_framing_start);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_geometry);
    RUN_TEST(test_access_bits);
    RUN_TEST(test_codec_and_dictionary);
    RUN_TEST(test_auth_success_failure_and_no_answer);
    RUN_TEST(test_dictionary_auth_and_block_io);
    RUN_TEST(test_trailer_write_gate);
    RUN_TEST(test_dump_flow_and_failures);
    RUN_TEST(test_dump_parser_rejects_malformed);
    RUN_TEST(test_register_transaction_boundaries);
    return UNITY_END();
}
