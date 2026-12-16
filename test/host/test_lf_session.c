/*
 * test_lf_session.c — one 125 kHz read and one 1-Wire scan (TASKS.md STARK-1105): a read over a
 * replayed EM4100 or HID capture stops as soon as two frames agree and turns the carrier off; an
 * empty field times out; a reader that does not start is reported; a full buffer keeps the newer
 * half. A scan finds a DS18B20 and a DS1990A, reads the thermometer's temperature, and sends
 * nothing but read commands; an empty bus and a held line are reported.
 */
#include <string.h>

#include "fake_lf_vectors.h"
#include "fake_onewire.h"
#include "fake_onewire_vectors.h"
#include "lf_session.h"
#include "unity.h"

typedef struct {
    const lf_sym_t *sym; /* NULL: a quiet field */
    size_t n;
    size_t pos;
    uint32_t now;
    bool started;
    bool on;
    unsigned starts, stops;
    stark_err_t start_err;
    size_t delay_edges; /* quiet edges before the tag appears */
} reader_t;

static reader_t r;
static lf_sym_t s_buf[LF_SESSION_BUF_EDGES];

static stark_err_t r_start(void *ctx)
{
    (void)ctx;
    r.starts++;
    if (r.start_err != STARK_OK) {
        return r.start_err;
    }
    r.on = true;
    return STARK_OK;
}
static size_t r_take(void *ctx, lf_sym_t *out, size_t max, uint32_t timeout_ms)
{
    (void)ctx;
    TEST_ASSERT_TRUE(r.on); /* never asked for edges with the carrier off */
    (void)timeout_ms;
    r.now += 20u; /* an RMT buffer of edges about every 20 ms */
    if (r.sym == NULL) {
        return 0;
    }
    size_t k = 0;
    size_t want = max < 512u ? max : 512u;
    while (k < want) {
        if (r.delay_edges > 0u) {
            r.delay_edges--;
            out[k] = (k % 2u == 0u) ? 3000 : -3000; /* noise: nothing decodes */
            k++;
            continue;
        }
        out[k++] = r.sym[r.pos];
        r.pos = (r.pos + 1u) % r.n;
    }
    return k;
}
static void r_stop(void *ctx)
{
    (void)ctx;
    r.stops++;
    r.on = false;
}
static uint32_t r_now(void *ctx)
{
    (void)ctx;
    return r.now;
}

static const lf_reader_io_t k_io = {r_start, r_take, r_stop, r_now, NULL};

void setUp(void)
{
    memset(&r, 0, sizeof r);
}
void tearDown(void)
{}

static void test_reads_an_em4100_tag(void)
{
    r.sym = k_lf_em_vecs[0].sym;
    r.n = k_lf_em_vecs[0].n;
    lf_tag_t t;
    TEST_ASSERT_EQUAL(STARK_OK, lf_session_read(&k_io, s_buf, LF_SESSION_BUF_EDGES, 2000u, &t));
    TEST_ASSERT_EQUAL(LF_TAG_EM4100, t.kind);
    TEST_ASSERT_EQUAL_HEX32(k_lf_em_vecs[0].id, t.em.id);
    TEST_ASSERT_GREATER_OR_EQUAL(LF_SESSION_FRAMES, t.em.frames);
    TEST_ASSERT_LESS_THAN(2000u, t.elapsed_ms); /* stopped early */
    TEST_ASSERT_EQUAL(1u, r.starts);
    TEST_ASSERT_EQUAL(1u, r.stops);
    TEST_ASSERT_FALSE(r.on);
}

static void test_reads_a_hid_card(void)
{
    r.sym = k_lf_hid_vecs[0].sym;
    r.n = k_lf_hid_vecs[0].n;
    lf_tag_t t;
    TEST_ASSERT_EQUAL(STARK_OK, lf_session_read(&k_io, s_buf, LF_SESSION_BUF_EDGES, 3000u, &t));
    TEST_ASSERT_EQUAL(LF_TAG_HID, t.kind);
    TEST_ASSERT_TRUE(k_lf_hid_vecs[0].data == t.hid.data);
    TEST_ASSERT_EQUAL(k_lf_hid_vecs[0].card, t.hid.card);
    TEST_ASSERT_FALSE(r.on);
}

static void test_every_em_vector_reads(void)
{
    for (size_t i = 0; i < FAKE_LF_EM_VECS; i++) {
        if (k_lf_em_vecs[i].fail != EM4100_OK) {
            continue;
        }
        memset(&r, 0, sizeof r);
        r.sym = k_lf_em_vecs[i].sym;
        r.n = k_lf_em_vecs[i].n;
        lf_tag_t t;
        TEST_ASSERT_EQUAL_MESSAGE(STARK_OK,
                                  lf_session_read(&k_io, s_buf, LF_SESSION_BUF_EDGES, 3000u, &t),
                                  k_lf_em_vecs[i].name);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(k_lf_em_vecs[i].id, t.em.id, k_lf_em_vecs[i].name);
    }
}

static void test_quiet_field_times_out(void)
{
    lf_tag_t t;
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND,
                      lf_session_read(&k_io, s_buf, LF_SESSION_BUF_EDGES, 1000u, &t));
    TEST_ASSERT_EQUAL(LF_TAG_NONE, t.kind);
    TEST_ASSERT_EQUAL(0u, t.edges);
    TEST_ASSERT_GREATER_OR_EQUAL(1000u, t.elapsed_ms);
    TEST_ASSERT_EQUAL(1u, r.stops);
}

static void test_late_tag_after_noise_still_reads(void)
{
    r.sym = k_lf_em_vecs[1].sym;
    r.n = k_lf_em_vecs[1].n;
    r.delay_edges = 12000u; /* more than the buffer: the newer half is kept */
    lf_tag_t t;
    TEST_ASSERT_EQUAL(STARK_OK, lf_session_read(&k_io, s_buf, LF_SESSION_BUF_EDGES, 5000u, &t));
    TEST_ASSERT_EQUAL_HEX32(k_lf_em_vecs[1].id, t.em.id);
}

static void test_reader_that_does_not_start(void)
{
    r.start_err = STARK_ERR_STATE;
    lf_tag_t t;
    TEST_ASSERT_EQUAL(STARK_ERR_STATE,
                      lf_session_read(&k_io, s_buf, LF_SESSION_BUF_EDGES, 1000u, &t));
    TEST_ASSERT_EQUAL(0u, r.stops);
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      lf_session_read(NULL, s_buf, LF_SESSION_BUF_EDGES, 1000u, &t));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, lf_session_read(&k_io, s_buf, 100u, 1000u, &t));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      lf_session_read(&k_io, NULL, LF_SESSION_BUF_EDGES, 1000u, &t));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG,
                      lf_session_read(&k_io, s_buf, LF_SESSION_BUF_EDGES, 1000u, NULL));
}

static void test_timeout_is_clamped(void)
{
    lf_tag_t t;
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND,
                      lf_session_read(&k_io, s_buf, LF_SESSION_BUF_EDGES, 60000u, &t));
    TEST_ASSERT_LESS_OR_EQUAL(LF_SESSION_MAX_MS + 100u, t.elapsed_ms);
}

/* ---- the 1-Wire scan ------------------------------------------------------------------- */

static fake_ow_t s_bus;
static const ow_bus_t s_ow = {fake_ow_reset, fake_ow_read_bit, fake_ow_write_bit, &s_bus};
static uint32_t s_slept;

static void sleep_ms(void *ctx, uint32_t ms)
{
    (void)ctx;
    s_slept += ms;
}

static void wire_thermometer_and_ibutton(void)
{
    fake_ow_init(&s_bus);
    s_bus.n = 2u;
    memcpy(s_bus.dev[0].rom, k_ow_roms[0], 8u); /* family 0x28 */
    memcpy(s_bus.dev[1].rom, k_ow_roms[1], 8u); /* family 0x01 */
    memcpy(s_bus.dev[0].scratch, k_ow_sps[5].sp, 9u);
    s_slept = 0u;
}

static void test_scan_finds_both_and_reads_the_temperature(void)
{
    wire_thermometer_and_ibutton();
    lf_ow_dev_t d[4];
    size_t n = 0;
    TEST_ASSERT_EQUAL(STARK_OK, lf_ow_scan(&s_ow, sleep_ms, NULL, d, 4u, &n));
    TEST_ASSERT_EQUAL(2u, n);
    unsigned thermos = 0;
    for (size_t i = 0; i < n; i++) {
        if (d[i].rom[0] == OW_FAMILY_DS18B20) {
            thermos++;
            TEST_ASSERT_TRUE(d[i].has_temp);
            TEST_ASSERT_EQUAL(k_ow_sps[5].c16, d[i].temp.c16);
        } else {
            TEST_ASSERT_EQUAL_HEX8(OW_FAMILY_DS1990A, d[i].rom[0]);
            TEST_ASSERT_FALSE(d[i].has_temp);
        }
    }
    TEST_ASSERT_EQUAL(1u, thermos);
    TEST_ASSERT_EQUAL(LF_OW_CONVERT_MS, s_slept);
    TEST_ASSERT_EQUAL(1u, s_bus.converts);
    /* Only read commands reached the wire. */
    for (unsigned i = 0; i < s_bus.nlog; i++) {
        TEST_ASSERT_TRUE(ow_command_allowed(s_bus.log[i]));
    }
}

static void test_scan_respects_max(void)
{
    wire_thermometer_and_ibutton();
    lf_ow_dev_t d[1];
    size_t n = 0;
    TEST_ASSERT_EQUAL(STARK_OK, lf_ow_scan(&s_ow, sleep_ms, NULL, d, 1u, &n));
    TEST_ASSERT_EQUAL(1u, n);
}

static void test_scan_empty_bus_and_held_line(void)
{
    fake_ow_init(&s_bus);
    lf_ow_dev_t d[4];
    size_t n = 9;
    TEST_ASSERT_EQUAL(STARK_OK, lf_ow_scan(&s_ow, sleep_ms, NULL, d, 4u, &n));
    TEST_ASSERT_EQUAL(0u, n);
    fake_ow_init(&s_bus);
    s_bus.stuck_low = true;
    TEST_ASSERT_EQUAL(STARK_ERR_IO, lf_ow_scan(&s_ow, sleep_ms, NULL, d, 4u, &n));
    TEST_ASSERT_EQUAL(0u, n);
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, lf_ow_scan(NULL, sleep_ms, NULL, d, 4u, &n));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, lf_ow_scan(&s_ow, NULL, NULL, d, 4u, &n));
}

static void test_thermometer_whose_read_fails(void)
{
    wire_thermometer_and_ibutton();
    memset(s_bus.dev[0].scratch, 0xFF, 9u); /* the CRC fails */
    lf_ow_dev_t d[4];
    size_t n = 0;
    TEST_ASSERT_EQUAL(STARK_OK, lf_ow_scan(&s_ow, sleep_ms, NULL, d, 4u, &n));
    for (size_t i = 0; i < n; i++) {
        if (d[i].rom[0] == OW_FAMILY_DS18B20) {
            TEST_ASSERT_FALSE(d[i].has_temp);
            TEST_ASSERT_TRUE(d[i].temp_failed);
        }
    }
    TEST_ASSERT_TRUE(lf_ow_is_thermometer(0x22u));
    TEST_ASSERT_FALSE(lf_ow_is_thermometer(0x10u)); /* DS18S20: another scratchpad */
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_reads_an_em4100_tag);
    RUN_TEST(test_reads_a_hid_card);
    RUN_TEST(test_every_em_vector_reads);
    RUN_TEST(test_quiet_field_times_out);
    RUN_TEST(test_late_tag_after_noise_still_reads);
    RUN_TEST(test_reader_that_does_not_start);
    RUN_TEST(test_timeout_is_clamped);
    RUN_TEST(test_scan_finds_both_and_reads_the_temperature);
    RUN_TEST(test_scan_respects_max);
    RUN_TEST(test_scan_empty_bus_and_held_line);
    RUN_TEST(test_thermometer_whose_read_fails);
    return UNITY_END();
}
