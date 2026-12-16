/*
 * test_onewire.c — the 1-Wire core (TASKS.md STARK-1103, scripts/gen_onewire_vectors.py): the
 * CRC-8 against the application-note example and every generated code, Read ROM and Search ROM
 * over modelled buses of 1, 2, 3 and 8 devices and two codes that differ in one serial bit, an
 * empty bus and a line held low, DS18B20 scratchpads at every resolution, and the read-only
 * command table (every byte 0-255).
 */
#include <string.h>

#include "fake_onewire.h"
#include "fake_onewire_vectors.h"
#include "onewire.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static fake_ow_t s_bus;
static ow_bus_t s_ow = {fake_ow_reset, fake_ow_read_bit, fake_ow_write_bit, &s_bus};

static void wire(const uint8_t *idx, unsigned n)
{
    fake_ow_init(&s_bus);
    s_bus.n = n;
    for (unsigned i = 0u; i < n; i++) {
        memcpy(s_bus.dev[i].rom, k_ow_roms[idx[i]], 8u);
    }
}

static void test_crc(void)
{
    static const uint8_t an[8] = {0x02, 0x1C, 0xB8, 0x01, 0x00, 0x00, 0x00, 0xA2};
    TEST_ASSERT_EQUAL_HEX8(0xA2u, ow_crc8(an, 7u));
    TEST_ASSERT_EQUAL_HEX8(0x00u, ow_crc8(an, 8u));
    TEST_ASSERT_TRUE(ow_rom_valid(an));
    TEST_ASSERT_EQUAL_HEX8(0x00u, ow_crc8(an, 0u));
    for (size_t i = 0u; i < sizeof k_ow_roms / sizeof k_ow_roms[0]; i++) {
        TEST_ASSERT_TRUE(ow_rom_valid(k_ow_roms[i]));
        uint8_t bad[8];
        memcpy(bad, k_ow_roms[i], 8u);
        bad[3] ^= 0x10u;
        TEST_ASSERT_FALSE(ow_rom_valid(bad));
    }
    static const uint8_t zero[8] = {0};
    TEST_ASSERT_FALSE(ow_rom_valid(zero)); /* CRC 0 of zeros, but family 0 */
}

static void test_family_names(void)
{
    TEST_ASSERT_EQUAL_STRING("DS18B20", ow_family_name(0x28u));
    TEST_ASSERT_EQUAL_STRING("DS1990A", ow_family_name(0x01u));
    TEST_ASSERT_EQUAL_STRING("DS18S20", ow_family_name(0x10u));
    TEST_ASSERT_EQUAL_STRING("DS1822", ow_family_name(0x22u));
    TEST_ASSERT_EQUAL_STRING("DS2431", ow_family_name(0x2Du));
    TEST_ASSERT_NULL(ow_family_name(0x7Fu));
}

static void test_command_table_exhaustive(void)
{
    unsigned allowed = 0u;
    for (unsigned c = 0u; c < 256u; c++) {
        fake_ow_init(&s_bus);
        s_bus.n = 1u;
        memcpy(s_bus.dev[0].rom, k_ow_roms[0], 8u);
        (void)fake_ow_reset(&s_bus);
        stark_err_t err = ow_command(&s_ow, (uint8_t)c);
        bool ok = c == 0x33u || c == 0xF0u || c == 0x55u || c == 0xCCu || c == 0x44u || c == 0xBEu;
        TEST_ASSERT_EQUAL(ok, ow_command_allowed((uint8_t)c));
        if (ok) {
            allowed++;
            TEST_ASSERT_EQUAL(STARK_OK, err);
            TEST_ASSERT_EQUAL(1u, s_bus.nlog);
            TEST_ASSERT_EQUAL_HEX8(c, s_bus.log[0]);
        } else {
            TEST_ASSERT_EQUAL(STARK_ERR_NOT_SUPPORTED, err);
            TEST_ASSERT_EQUAL(0u, s_bus.nlog); /* nothing reached the wire */
            TEST_ASSERT_EQUAL(0u, s_bus.nbits);
        }
    }
    TEST_ASSERT_EQUAL(6u, allowed);
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ow_command(NULL, 0x33u));
}

static void test_read_rom(void)
{
    uint8_t one[1] = {5};
    wire(one, 1u);
    uint8_t rom[8];
    TEST_ASSERT_EQUAL(STARK_OK, ow_read_rom(&s_ow, rom));
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_ow_roms[5], rom, 8);
    /* Two devices answer at once: the wired-AND fails the CRC. */
    uint8_t two[2] = {0, 1};
    wire(two, 2u);
    TEST_ASSERT_EQUAL(STARK_ERR_IO, ow_read_rom(&s_ow, rom));
    wire(NULL, 0u);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, ow_read_rom(&s_ow, rom));
    fake_ow_init(&s_bus);
    s_bus.stuck_low = true;
    TEST_ASSERT_EQUAL(STARK_ERR_IO, ow_read_rom(&s_ow, rom));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ow_read_rom(NULL, rom));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ow_read_rom(&s_ow, NULL));
}

static void test_search_buses(void)
{
    for (size_t b = 0u; b < FAKE_OW_BUSES; b++) {
        const fake_ow_bus_vec_t *v = &k_ow_buses[b];
        wire(v->dev, v->n);
        ow_search_t s;
        memset(&s, 0, sizeof s);
        unsigned found = 0u;
        while (ow_search_next(&s, &s_ow) == STARK_OK) {
            TEST_ASSERT_LESS_THAN_MESSAGE(v->n, found, v->name);
            TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(k_ow_roms[v->order[found]], s.rom, 8, v->name);
            found++;
        }
        TEST_ASSERT_EQUAL_MESSAGE(v->n, found, v->name);
        TEST_ASSERT_TRUE_MESSAGE(s.done, v->name);
        TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, ow_search_next(&s, &s_ow));
        /* Only Search ROM was ever sent. */
        for (unsigned i = 0u; i < s_bus.nlog; i++) {
            TEST_ASSERT_EQUAL_HEX8(0xF0u, s_bus.log[i]);
        }
    }
}

static void test_search_empty_and_stuck(void)
{
    ow_search_t s;
    memset(&s, 0, sizeof s);
    wire(NULL, 0u);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, ow_search_next(&s, &s_ow));
    memset(&s, 0, sizeof s);
    fake_ow_init(&s_bus);
    s_bus.stuck_low = true; /* presence, then 0 on every read: an all-zero code */
    TEST_ASSERT_EQUAL(STARK_ERR_IO, ow_search_next(&s, &s_ow));
    TEST_ASSERT_TRUE(s.done);
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, ow_search_next(&s, &s_ow));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ow_search_next(NULL, &s_ow));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ow_search_next(&s, NULL));
}

static bool vanish_reset(void *ctx)
{
    fake_ow_t *b = ctx;
    bool p = fake_ow_reset(ctx);
    for (unsigned k = 0u; k < FAKE_OW_MAX; k++) {
        b->active[k] = false; /* answered the reset, then left */
    }
    return p;
}

static void test_search_device_leaves(void)
{
    uint8_t one[1] = {0};
    wire(one, 1u);
    ow_bus_t bus = {vanish_reset, fake_ow_read_bit, fake_ow_write_bit, &s_bus};
    ow_search_t s;
    memset(&s, 0, sizeof s);
    TEST_ASSERT_EQUAL(STARK_ERR_IO, ow_search_next(&s, &bus));
    TEST_ASSERT_TRUE(s.done);
}

static void test_match_and_scratchpad(void)
{
    uint8_t three[3] = {2, 3, 4};
    wire(three, 3u);
    memcpy(s_bus.dev[1].scratch, k_ow_sps[5].sp, 9u);
    TEST_ASSERT_TRUE(fake_ow_reset(&s_bus));
    TEST_ASSERT_EQUAL(STARK_OK, ow_match_rom(&s_ow, k_ow_roms[3]));
    TEST_ASSERT_EQUAL(STARK_OK, ow_command(&s_ow, OW_CMD_READ_SCRATCHPAD));
    uint8_t sp[9];
    ow_read_bytes(&s_ow, sp, 9u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY(k_ow_sps[5].sp, sp, 9);
    ds18b20_t t;
    TEST_ASSERT_EQUAL(STARK_OK, ds18b20_scratchpad(sp, &t));
    TEST_ASSERT_EQUAL(k_ow_sps[5].c16, t.c16);
    /* Skip ROM and Convert T on a single device. */
    TEST_ASSERT_TRUE(fake_ow_reset(&s_bus));
    TEST_ASSERT_EQUAL(STARK_OK, ow_command(&s_ow, OW_CMD_SKIP_ROM));
    TEST_ASSERT_EQUAL(STARK_OK, ow_command(&s_ow, OW_CMD_CONVERT_T));
    TEST_ASSERT_EQUAL(1u, s_bus.converts);
    TEST_ASSERT_TRUE(fake_ow_read_bit(&s_bus)); /* conversion done */
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ow_match_rom(NULL, k_ow_roms[0]));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ow_match_rom(&s_ow, NULL));
}

static void test_scratchpads(void)
{
    for (size_t i = 0u; i < FAKE_OW_SPS; i++) {
        const fake_ow_sp_vec_t *v = &k_ow_sps[i];
        ds18b20_t t;
        TEST_ASSERT_EQUAL(STARK_OK, ds18b20_scratchpad(v->sp, &t));
        TEST_ASSERT_EQUAL(v->resolution, t.resolution);
        TEST_ASSERT_EQUAL(v->c16, t.c16);
        TEST_ASSERT_EQUAL(v->power_on_value, t.power_on_value);
        uint8_t bad[9];
        memcpy(bad, v->sp, 9u);
        bad[0] ^= 0x01u;
        TEST_ASSERT_EQUAL(STARK_ERR_IO, ds18b20_scratchpad(bad, &t));
    }
    static const uint8_t ff[9] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
    static const uint8_t zero[9] = {0};
    ds18b20_t t;
    TEST_ASSERT_EQUAL(STARK_ERR_IO, ds18b20_scratchpad(ff, &t));
    TEST_ASSERT_EQUAL(STARK_ERR_IO, ds18b20_scratchpad(zero, &t));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ds18b20_scratchpad(NULL, &t));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, ds18b20_scratchpad(ff, NULL));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_crc);
    RUN_TEST(test_family_names);
    RUN_TEST(test_command_table_exhaustive);
    RUN_TEST(test_read_rom);
    RUN_TEST(test_search_buses);
    RUN_TEST(test_search_empty_and_stuck);
    RUN_TEST(test_search_device_leaves);
    RUN_TEST(test_match_and_scratchpad);
    RUN_TEST(test_scratchpads);
    return UNITY_END();
}
