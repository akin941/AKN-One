/*
 * test_hid_prox.c — HID Prox FSK2a decode against the generated vectors (TASKS.md STARK-1102,
 * scripts/gen_lf_vectors.py): 30 H10301 credentials with jitter and either start phase, a
 * parity error, no preamble, a truncated frame, a broken Manchester pair, a 30-bit format; and
 * the two LF decoders never claiming each other's tags.
 */
#include <string.h>

#include "em4100.h"
#include "fake_lf_vectors.h"
#include "hid_prox.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_vectors(void)
{
    unsigned ok = 0u;
    for (size_t i = 0u; i < FAKE_LF_HID_VECS; i++) {
        const fake_lf_hid_vec_t *v = &k_lf_hid_vecs[i];
        hid_tag_t t;
        stark_err_t err = hid_decode(v->sym, v->n, &t);
        if (v->fail == HID_OK) {
            TEST_ASSERT_EQUAL_MESSAGE(STARK_OK, err, v->name);
            TEST_ASSERT_TRUE_MESSAGE(v->data == t.data, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(v->frames, t.frames, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(0, t.others, v->name);
            if (t.bits == 26u) {
                TEST_ASSERT_TRUE_MESSAGE(t.h10301, v->name);
                TEST_ASSERT_EQUAL_MESSAGE(v->facility, t.facility, v->name);
                TEST_ASSERT_EQUAL_MESSAGE(v->card, t.card, v->name);
            }
            ok++;
        } else {
            TEST_ASSERT_EQUAL_MESSAGE(STARK_ERR_NOT_FOUND, err, v->name);
            TEST_ASSERT_EQUAL_MESSAGE(v->fail, t.fail, v->name);
        }
    }
    TEST_ASSERT_EQUAL(31u, ok);
}

static void test_format(void)
{
    hid_tag_t t;
    /* 30-bit: a length and no fields. */
    uint64_t d30 = ((uint64_t)1u << 37) | ((uint64_t)1u << 30) | 0x2345678u;
    TEST_ASSERT_EQUAL(HID_OK, hid_format(d30, &t));
    TEST_ASSERT_EQUAL(30u, t.bits);
    TEST_ASSERT_FALSE(t.h10301);
    /* No bit 37: no length. */
    TEST_ASSERT_EQUAL(HID_OK, hid_format(0x123456u, &t));
    TEST_ASSERT_EQUAL(0u, t.bits);
    /* Bits above 37: no length. */
    TEST_ASSERT_EQUAL(HID_OK, hid_format(((uint64_t)1u << 40) | ((uint64_t)1u << 37) | 1u, &t));
    TEST_ASSERT_EQUAL(0u, t.bits);
    /* H10301 with FC 0 and card 0: even parity 0, odd parity 1. */
    uint64_t z = ((uint64_t)1u << 37) | ((uint64_t)1u << 26) | 1u;
    TEST_ASSERT_EQUAL(HID_OK, hid_format(z, &t));
    TEST_ASSERT_TRUE(t.h10301);
    TEST_ASSERT_EQUAL(0u, t.facility);
    TEST_ASSERT_EQUAL(0u, t.card);
    TEST_ASSERT_EQUAL(HID_PARITY, hid_format(z ^ 1u, &t));
    TEST_ASSERT_EQUAL(HID_PARITY, hid_format(z ^ ((uint64_t)1u << 25), &t));
}

static void test_fail_strings(void)
{
    TEST_ASSERT_EQUAL_STRING("ok", hid_fail_str(HID_OK));
    TEST_ASSERT_EQUAL_STRING("not fsk", hid_fail_str(HID_NOT_FSK));
    TEST_ASSERT_EQUAL_STRING("no preamble", hid_fail_str(HID_NO_PREAMBLE));
    TEST_ASSERT_EQUAL_STRING("manchester", hid_fail_str(HID_MANCHESTER));
    TEST_ASSERT_EQUAL_STRING("parity", hid_fail_str(HID_PARITY));
    TEST_ASSERT_EQUAL_STRING("?", hid_fail_str((hid_fail_t)42));
}

static void test_decoders_do_not_cross(void)
{
    for (size_t i = 0u; i < FAKE_LF_EM_VECS; i++) {
        hid_tag_t h;
        TEST_ASSERT_EQUAL_MESSAGE(STARK_ERR_NOT_FOUND,
                                  hid_decode(k_lf_em_vecs[i].sym, k_lf_em_vecs[i].n, &h),
                                  k_lf_em_vecs[i].name);
        TEST_ASSERT_EQUAL_MESSAGE(HID_NOT_FSK, h.fail, k_lf_em_vecs[i].name);
    }
    for (size_t i = 0u; i < FAKE_LF_HID_VECS; i++) {
        em4100_tag_t e;
        TEST_ASSERT_EQUAL_MESSAGE(STARK_ERR_NOT_FOUND,
                                  em4100_decode(k_lf_hid_vecs[i].sym, k_lf_hid_vecs[i].n, &e),
                                  k_lf_hid_vecs[i].name);
        TEST_ASSERT_EQUAL_MESSAGE(EM4100_NO_HEADER, e.fail, k_lf_hid_vecs[i].name);
    }
}

static void test_every_prefix_is_safe(void)
{
    const fake_lf_hid_vec_t *v = &k_lf_hid_vecs[0];
    for (uint16_t n = 0u; n <= v->n; n++) {
        hid_tag_t t;
        if (hid_decode(v->sym, n, &t) == STARK_OK) {
            TEST_ASSERT_TRUE(t.data == v->data);
        }
    }
}

static unsigned s_raw;
static unsigned s_breaks;
static void count(void *ctx, uint8_t bit)
{
    (void)ctx;
    if (bit == LF_BIT_BREAK) {
        s_breaks++;
    } else {
        s_raw++;
    }
}

static void test_demod_basics(void)
{
    /* 5 cycles of fc/10 (one bit of 1), then 6 of fc/8 (about one bit of 0). */
    lf_sym_t s[22];
    for (unsigned i = 0u; i < 10u; i++) {
        s[i] = (i % 2u == 0u) ? 40 : -40;
    }
    for (unsigned i = 10u; i < 22u; i++) {
        s[i] = (i % 2u == 0u) ? 32 : -32;
    }
    s_raw = 0u;
    s_breaks = 0u;
    TEST_ASSERT_EQUAL(2u, hid_fsk_demod(s, 22u, count, NULL));
    TEST_ASSERT_EQUAL(1u, s_breaks); /* the end */
    /* Two same-level pulses and a period out of range break the stream. */
    lf_sym_t b[] = {40, 40, -40, 40, -400, 40, -40};
    s_breaks = 0u;
    (void)hid_fsk_demod(b, 7u, count, NULL);
    TEST_ASSERT_EQUAL(3u, s_breaks);
    TEST_ASSERT_EQUAL(0u, hid_fsk_demod(NULL, 4u, count, NULL));
    TEST_ASSERT_EQUAL(2u, hid_fsk_demod(s, 22u, NULL, NULL));
}

static void test_bad_args(void)
{
    hid_tag_t t;
    lf_sym_t s = 40;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, hid_decode(NULL, 1u, &t));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, hid_decode(&s, 1u, NULL));
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_FOUND, hid_decode(&s, 1u, &t));
    TEST_ASSERT_EQUAL(HID_NOT_FSK, t.fail);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_vectors);
    RUN_TEST(test_format);
    RUN_TEST(test_fail_strings);
    RUN_TEST(test_decoders_do_not_cross);
    RUN_TEST(test_every_prefix_is_safe);
    RUN_TEST(test_demod_basics);
    RUN_TEST(test_bad_args);
    return UNITY_END();
}
