/*
 * test_em4100.c — EM4100 decode against the generated vectors (TASKS.md STARK-1101,
 * scripts/gen_lf_vectors.py): every built tag read back with its rate, polarity and frame
 * count; single frames with one bit flipped, a truncated frame and noise reported as the
 * failure they are; the frame checker and the Manchester demodulator on their own.
 */
#include <string.h>

#include "em4100.h"
#include "fake_lf_vectors.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

/* A frame built here from the datasheet layout, independently of em4100.c. */
static uint64_t frame_of(uint8_t version, uint32_t id)
{
    uint64_t data = ((uint64_t)version << 32) | id;
    uint64_t f = 0x1FFu; /* the header */
    unsigned cols = 0u;
    for (int r = 9; r >= 0; r--) {
        unsigned nib = (unsigned)((data >> (4 * r)) & 0xFu);
        unsigned p = (unsigned)__builtin_popcount(nib) & 1u;
        f = (f << 5) | (nib << 1) | p;
        cols ^= nib;
    }
    f = (f << 4) | cols;
    return f << 1; /* the stop bit */
}

static void test_frame_layout(void)
{
    uint8_t v = 0u;
    uint32_t id = 0u;
    uint64_t f = frame_of(0x5Au, 0x12345678u);
    TEST_ASSERT_EQUAL(EM4100_OK, em4100_frame(f, &v, &id));
    TEST_ASSERT_EQUAL_HEX8(0x5Au, v);
    TEST_ASSERT_EQUAL_HEX32(0x12345678u, id);
    TEST_ASSERT_EQUAL(EM4100_OK, em4100_frame(frame_of(0u, 0u), NULL, NULL));
    TEST_ASSERT_EQUAL(EM4100_OK, em4100_frame(frame_of(0xFFu, 0xFFFFFFFFu), &v, &id));
    TEST_ASSERT_EQUAL_HEX32(0xFFFFFFFFu, id);
}

static void test_frame_every_single_flip(void)
{
    uint64_t f = frame_of(0xA5u, 0x0BADF00Du);
    for (unsigned bit = 0u; bit < 64u; bit++) {
        uint64_t g = f ^ ((uint64_t)1u << bit);
        em4100_fail_t got = em4100_frame(g, NULL, NULL);
        em4100_fail_t want;
        if (bit >= 55u) {
            want = EM4100_NO_HEADER;
        } else if (bit == 0u) {
            want = EM4100_STOP;
        } else if (bit >= 5u) {
            want = EM4100_ROW_PARITY;
        } else {
            want = EM4100_COL_PARITY;
        }
        TEST_ASSERT_EQUAL_MESSAGE(want, got, "bit");
    }
}

static void test_fail_strings(void)
{
    TEST_ASSERT_EQUAL_STRING("ok", em4100_fail_str(EM4100_OK));
    TEST_ASSERT_EQUAL_STRING("no header", em4100_fail_str(EM4100_NO_HEADER));
    TEST_ASSERT_EQUAL_STRING("stop bit", em4100_fail_str(EM4100_STOP));
    TEST_ASSERT_EQUAL_STRING("row parity", em4100_fail_str(EM4100_ROW_PARITY));
    TEST_ASSERT_EQUAL_STRING("column parity", em4100_fail_str(EM4100_COL_PARITY));
    TEST_ASSERT_EQUAL_STRING("?", em4100_fail_str((em4100_fail_t)99));
}

static void test_vectors(void)
{
    unsigned ok = 0u;
    for (size_t i = 0u; i < FAKE_LF_EM_VECS; i++) {
        const fake_lf_em_vec_t *v = &k_lf_em_vecs[i];
        em4100_tag_t t;
        stark_err_t err = em4100_decode(v->sym, v->n, &t);
        if (v->fail == EM4100_OK) {
            TEST_ASSERT_EQUAL_MESSAGE(STARK_OK, err, v->name);
            TEST_ASSERT_EQUAL_HEX8_MESSAGE(v->version, t.version, v->name);
            TEST_ASSERT_EQUAL_HEX32_MESSAGE(v->id, t.id, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(v->rate, t.rate, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(v->inverted, t.inverted, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(v->frames, t.frames, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(0, t.others, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(EM4100_OK, t.fail, v->name);
            ok++;
        } else {
            TEST_ASSERT_EQUAL_MESSAGE(STARK_ERR_NOT_FOUND, err, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(v->fail, t.fail, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(0, t.frames, v->name);
        }
    }
    TEST_ASSERT_EQUAL(51u, ok); /* 50 built tags and two exact frames back to back */
}

static void test_every_prefix_is_safe(void)
{
    /* ASan catches any read past the end; a prefix never decodes to a different tag. */
    const fake_lf_em_vec_t *v = &k_lf_em_vecs[0];
    for (uint16_t n = 0u; n <= v->n; n++) {
        em4100_tag_t t;
        if (em4100_decode(v->sym, n, &t) == STARK_OK) {
            TEST_ASSERT_EQUAL_HEX32(v->id, t.id);
        }
    }
}

static void test_bad_args(void)
{
    em4100_tag_t t;
    lf_sym_t s = 256;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, em4100_decode(NULL, 1u, &t));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, em4100_decode(&s, 1u, NULL));
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, em4100_decode(&s, 0u, &t));
    TEST_ASSERT_EQUAL(EM4100_NO_HEADER, t.fail);
}

static void test_halves(void)
{
    TEST_ASSERT_EQUAL(0u, lf_halves(0, 512u));
    TEST_ASSERT_EQUAL(0u, lf_halves(127, 512u));
    TEST_ASSERT_EQUAL(1u, lf_halves(128, 512u));
    TEST_ASSERT_EQUAL(1u, lf_halves(-383, 512u));
    TEST_ASSERT_EQUAL(2u, lf_halves(384, 512u));
    TEST_ASSERT_EQUAL(2u, lf_halves(-640, 512u));
    TEST_ASSERT_EQUAL(0u, lf_halves(641, 512u));
    TEST_ASSERT_EQUAL(0u, lf_halves(INT32_MIN, 512u));
    TEST_ASSERT_EQUAL(0u, lf_halves(100, 0u));
    TEST_ASSERT_EQUAL(256u, lf_bit_us(32u));
}

typedef struct {
    char bits[64];
    size_t n;
    unsigned breaks;
} collect_t;

static void collect(void *ctx, uint8_t bit)
{
    collect_t *c = ctx;
    if (bit == LF_BIT_BREAK) {
        c->breaks++;
        return;
    }
    if (c->n < sizeof c->bits) {
        c->bits[c->n++] = (char)('0' + bit);
    }
}

static void test_manchester_basics(void)
{
    /* 1 1 0 1 0 0 at 512 us: H L H L L H H L L H L H (ones high first). */
    static const lf_sym_t s[] = {256, -256, 256, -512, 512, -512, 256, -256, 256};
    collect_t c;
    memset(&c, 0, sizeof c);
    TEST_ASSERT_EQUAL(6u, lf_manchester(s, 9u, 512u, false, collect, &c));
    TEST_ASSERT_EQUAL_STRING_LEN("110100", c.bits, 6);
    TEST_ASSERT_EQUAL(1u, c.breaks); /* the end of the run */
    memset(&c, 0, sizeof c);
    TEST_ASSERT_EQUAL(6u, lf_manchester(s, 9u, 512u, true, collect, &c));
    TEST_ASSERT_EQUAL_STRING_LEN("001011", c.bits, 6);
    /* Starting mid-bit: the first half is skipped (phase 1). */
    static const lf_sym_t m[] = {-512, 512, -512, 256, -256};
    memset(&c, 0, sizeof c);
    TEST_ASSERT_EQUAL(3u, lf_manchester(m, 5u, 512u, false, collect, &c));
    TEST_ASSERT_EQUAL_STRING_LEN("010", c.bits, 3);
    /* An invalid pulse and two same-level pulses split the stream. */
    static const lf_sym_t b[] = {256, -256, 3000, 256, -256, -256, 256};
    memset(&c, 0, sizeof c);
    (void)lf_manchester(b, 7u, 512u, false, collect, &c);
    TEST_ASSERT_EQUAL(3u, c.breaks);
    TEST_ASSERT_EQUAL(0u, lf_manchester(NULL, 3u, 512u, false, collect, &c));
    TEST_ASSERT_EQUAL(6u, lf_manchester(s, 9u, 512u, false, NULL, NULL));
}

static void test_invalid_pair_breaks(void)
{
    /* H H L H H: on either phase one pair has no change, so the tie keeps phase 0 and the
     * first pair (high, high) is a break before the run's end. */
    static const lf_sym_t s[] = {512, -256, 512};
    collect_t c;
    memset(&c, 0, sizeof c);
    TEST_ASSERT_EQUAL(1u, lf_manchester(s, 3u, 512u, false, collect, &c));
    TEST_ASSERT_EQUAL(2u, c.breaks);
    TEST_ASSERT_EQUAL_STRING_LEN("0", c.bits, 1);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_frame_layout);
    RUN_TEST(test_frame_every_single_flip);
    RUN_TEST(test_fail_strings);
    RUN_TEST(test_vectors);
    RUN_TEST(test_every_prefix_is_safe);
    RUN_TEST(test_bad_args);
    RUN_TEST(test_halves);
    RUN_TEST(test_manchester_basics);
    RUN_TEST(test_invalid_pair_breaks);
    return UNITY_END();
}
