/*
 * test_hid_script.c — the `stark-hid v1` parser and the output policy (TASKS.md STARK-1202,
 * scripts/gen_hid_vectors.py): every vector's error, line, counts, steps, estimate and verdict
 * against the independent reference, and each ADR-0036 §4 limit accepted at its value and
 * refused one past it.
 */
#include <string.h>

#include "fake_hid_vectors.h"
#include "hid_policy.h"
#include "hid_script.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

#define CAP 256u
static hid_step_t s_steps[CAP];
static char s_buf[70000];
static size_t s_len;

static void test_vectors(void)
{
    for (size_t i = 0u; i < FAKE_HID_SCRIPTS; i++) {
        const fake_hid_script_vec_t *v = &k_hid_scripts[i];
        hid_script_t s;
        hid_parse_err_t err = hid_script_parse(v->script, v->script_len, s_steps, CAP, &s);
        TEST_ASSERT_EQUAL_MESSAGE(v->err, err, v->name);
        TEST_ASSERT_EQUAL_MESSAGE(v->err, s.err, v->name);
        TEST_ASSERT_EQUAL_UINT16_MESSAGE(v->err_line, s.err_line, v->name);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(v->lines, s.lines, v->name);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(v->keys, s.keys, v->name);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(v->delay_ms, s.delay_ms, v->name);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(v->max_delay_ms, s.max_delay_ms, v->name);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(v->script_len, s.bytes, v->name);
        TEST_ASSERT_EQUAL_MESSAGE(v->verdict, hid_policy_check(&s), v->name);
        TEST_ASSERT_FALSE(s.overflow);
        if (err != HID_PARSE_OK) {
            continue;
        }
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(v->estimate_ms, hid_policy_estimate_ms(&s), v->name);
        TEST_ASSERT_EQUAL_size_t_MESSAGE(v->n, s.n, v->name);
        for (size_t k = 0u; k < s.n; k++) {
            const fake_hid_step_vec_t *w = &v->steps[k];
            const hid_step_t *g = &s_steps[k];
            TEST_ASSERT_EQUAL_UINT16_MESSAGE(w->line, g->line, v->name);
            switch (w->kind) {
                case 'T':
                    TEST_ASSERT_EQUAL_MESSAGE(HID_STEP_TEXT, g->kind, v->name);
                    TEST_ASSERT_EQUAL_size_t_MESSAGE(strlen(w->text), g->len, v->name);
                    TEST_ASSERT_EQUAL_MEMORY_MESSAGE(w->text, v->script + g->off, g->len, v->name);
                    break;
                case 'K':
                    TEST_ASSERT_EQUAL_MESSAGE(HID_STEP_KEY, g->kind, v->name);
                    TEST_ASSERT_EQUAL_HEX8_MESSAGE(w->mods, g->mods, v->name);
                    TEST_ASSERT_EQUAL_HEX8_MESSAGE(w->usage, g->usage, v->name);
                    break;
                default:
                    TEST_ASSERT_EQUAL_MESSAGE(HID_STEP_DELAY, g->kind, v->name);
                    TEST_ASSERT_EQUAL_UINT16_MESSAGE(w->ms, g->ms, v->name);
                    break;
            }
        }
    }
}

static void put(const char *text)
{
    size_t n = strlen(text);
    TEST_ASSERT_TRUE(s_len + n < sizeof s_buf);
    memcpy(s_buf + s_len, text, n);
    s_len += n;
}

static void put_n(char c, size_t n)
{
    TEST_ASSERT_TRUE(s_len + n < sizeof s_buf);
    memset(s_buf + s_len, c, n);
    s_len += n;
}

static void start(void)
{
    s_len = 0u;
    put("# stark-hid v1\n");
}

static hid_policy_verdict_t verdict(hid_script_t *s)
{
    hid_script_parse(s_buf, s_len, s_steps, CAP, s);
    return hid_policy_check(s);
}

static void test_size_limit(void)
{
    hid_script_t s;
    start();
    for (unsigned i = 0u; i < 20u; i++) {
        put("#");
        put_n('c', 199u);
        put("\n");
    }
    put("#");
    put_n('c', 59u);
    put("\n");
    TEST_ASSERT_EQUAL_size_t(4096u, s_len);
    TEST_ASSERT_EQUAL(HID_POLICY_OK, hid_policy_check_size(s_len));
    TEST_ASSERT_EQUAL(HID_POLICY_OK, verdict(&s));
    s_len--;
    put("c\n");
    TEST_ASSERT_EQUAL_size_t(4097u, s_len);
    TEST_ASSERT_EQUAL(HID_POLICY_SIZE, hid_policy_check_size(s_len));
    TEST_ASSERT_EQUAL(HID_POLICY_SIZE, verdict(&s));
}

static void test_line_limit(void)
{
    hid_script_t s;
    start();
    for (unsigned i = 0u; i < 255u; i++) {
        put("TAB\n");
    }
    TEST_ASSERT_EQUAL(HID_POLICY_OK, verdict(&s));
    TEST_ASSERT_EQUAL_UINT32(256u, s.lines);
    TEST_ASSERT_EQUAL_size_t(255u, s.n);
    put("\n"); /* a blank line counts */
    TEST_ASSERT_EQUAL(HID_POLICY_LINES, verdict(&s));
    TEST_ASSERT_EQUAL_UINT32(257u, s.lines);
}

static void test_step_overflow_is_refused(void)
{
    hid_script_t s;
    start();
    for (unsigned i = 0u; i < 300u; i++) {
        put("TAB\n");
    }
    TEST_ASSERT_EQUAL(HID_PARSE_OK, hid_script_parse(s_buf, s_len, s_steps, 4u, &s));
    TEST_ASSERT_EQUAL_size_t(4u, s.n);
    TEST_ASSERT_TRUE(s.overflow);
    TEST_ASSERT_EQUAL_UINT32(300u, s.keys); /* still counted */
    TEST_ASSERT_EQUAL(HID_POLICY_LINES, hid_policy_check(&s));
}

static void test_key_limit(void)
{
    hid_script_t s;
    start();
    for (unsigned i = 0u; i < 10u; i++) {
        put("TEXT ");
        put_n('a', 200u);
        put("\n");
    }
    put("TEXT ");
    put_n('a', 47u);
    put("\n");
    put("ENTER\n");
    TEST_ASSERT_EQUAL(HID_POLICY_OK, verdict(&s));
    TEST_ASSERT_EQUAL_UINT32(2048u, s.keys);
    TEST_ASSERT_EQUAL_UINT32(40960u, hid_policy_estimate_ms(&s));
    put("TAB\n");
    TEST_ASSERT_EQUAL(HID_POLICY_KEYS, verdict(&s));
}

static void test_delay_limit(void)
{
    hid_script_t s;
    start();
    put("DELAY 10000\n");
    TEST_ASSERT_EQUAL(HID_POLICY_OK, verdict(&s));
    start();
    put("DELAY 10001\n");
    TEST_ASSERT_EQUAL(HID_POLICY_DELAY, verdict(&s));
}

static void test_duration_limit(void)
{
    hid_script_t s;
    start();
    for (unsigned i = 0u; i < 12u; i++) {
        put("DELAY 10000\n");
    }
    TEST_ASSERT_EQUAL(HID_POLICY_OK, verdict(&s));
    TEST_ASSERT_EQUAL_UINT32(120000u, hid_policy_estimate_ms(&s));
    start();
    for (unsigned i = 0u; i < 11u; i++) {
        put("DELAY 10000\n");
    }
    put("DELAY 9999\nDELAY 2\n");
    TEST_ASSERT_EQUAL(HID_POLICY_DURATION, verdict(&s));
    TEST_ASSERT_EQUAL_UINT32(120001u, hid_policy_estimate_ms(&s));
}

static void test_too_big_for_offsets(void)
{
    hid_script_t s;
    start();
    put_n('#', 65536u - s_len);
    TEST_ASSERT_EQUAL(HID_PARSE_TOO_BIG, hid_script_parse(s_buf, s_len, s_steps, CAP, &s));
    TEST_ASSERT_EQUAL(HID_POLICY_SIZE, hid_policy_check(&s));
}

static void test_reason_strings(void)
{
    for (int e = HID_PARSE_OK; e <= HID_PARSE_TOO_BIG; e++) {
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", hid_parse_err_str((hid_parse_err_t)e)));
    }
    for (int v = HID_POLICY_OK; v <= HID_POLICY_INVALID; v++) {
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", hid_policy_str((hid_policy_verdict_t)v)));
    }
    TEST_ASSERT_EQUAL_STRING("keystrokes", hid_policy_str(HID_POLICY_KEYS));
    TEST_ASSERT_EQUAL_STRING("unknown command", hid_parse_err_str(HID_PARSE_UNKNOWN));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_vectors);
    RUN_TEST(test_size_limit);
    RUN_TEST(test_line_limit);
    RUN_TEST(test_step_overflow_is_refused);
    RUN_TEST(test_key_limit);
    RUN_TEST(test_delay_limit);
    RUN_TEST(test_duration_limit);
    RUN_TEST(test_too_big_for_offsets);
    RUN_TEST(test_reason_strings);
    return UNITY_END();
}
