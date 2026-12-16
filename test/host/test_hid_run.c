/*
 * test_hid_run.c — the USB-HID runner (TASKS.md STARK-1203, scripts/gen_hid_vectors.py): report
 * sequences against the reference, the 10 ms pacing on every accepted vector, an abort at every
 * millisecond of a run and a sink failure at every report (each ending with one release), a
 * trailing delay, the clock's wrap, and scripts the policy refuses never started.
 */
#include <string.h>

#include "fake_hid_vectors.h"
#include "hid_policy.h"
#include "hid_run.h"
#include "hid_script.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

#define CAP      256u
#define MAX_REPS 512u

typedef struct {
    uint32_t t;
    uint8_t rep[HID_REPORT_BYTES];
} rec_t;

static hid_step_t s_steps[CAP];
static rec_t s_recs[MAX_REPS];
static size_t s_nrec;
static uint32_t s_now;
static size_t s_fail_at; /* the sink refuses report number s_fail_at (0-based); SIZE_MAX: never */
static size_t s_calls;

static bool sink(void *ctx, const uint8_t report[HID_REPORT_BYTES])
{
    (void)ctx;
    size_t call = s_calls++;
    TEST_ASSERT_TRUE(s_nrec < MAX_REPS);
    s_recs[s_nrec].t = s_now;
    memcpy(s_recs[s_nrec].rep, report, HID_REPORT_BYTES);
    s_nrec++;
    return call != s_fail_at;
}

static void reset_sink(void)
{
    s_nrec = 0u;
    s_calls = 0u;
    s_fail_at = SIZE_MAX;
}

static const fake_hid_script_vec_t *script(const char *name)
{
    for (size_t i = 0u; i < FAKE_HID_SCRIPTS; i++) {
        if (strcmp(k_hid_scripts[i].name, name) == 0) {
            return &k_hid_scripts[i];
        }
    }
    TEST_FAIL_MESSAGE("no such vector");
    return NULL;
}

static bool is_release(const uint8_t *rep)
{
    static const uint8_t zero[HID_REPORT_BYTES] = {0};
    return memcmp(rep, zero, HID_REPORT_BYTES) == 0;
}

/* Starts `v` at `t0` and polls every millisecond until it stops, aborting at `abort_at` (relative
 * to t0) unless it is UINT32_MAX. Returns the final state. */
static hid_run_state_t run(const fake_hid_script_vec_t *v, uint32_t t0, uint32_t abort_at,
                           hid_run_t *r)
{
    hid_script_t s;
    TEST_ASSERT_EQUAL(HID_PARSE_OK, hid_script_parse(v->script, v->script_len, s_steps, CAP, &s));
    s_now = t0;
    TEST_ASSERT_TRUE(hid_run_start(r, v->script, &s, s_steps, sink, NULL, s_now));
    for (uint32_t k = 0u; k < 200000u; k++) {
        s_now = t0 + k;
        if (k == abort_at) {
            hid_run_abort(r, s_now);
        }
        if (hid_run_poll(r, s_now) != HID_RUN_RUNNING) {
            return r->state;
        }
    }
    TEST_FAIL_MESSAGE("the run never ended");
    return r->state;
}

static void assert_paced(const char *what)
{
    for (size_t i = 1u; i < s_nrec; i++) {
        TEST_ASSERT_TRUE_MESSAGE(s_recs[i].t - s_recs[i - 1u].t >= HID_POLICY_REPORT_MS, what);
    }
}

static void test_sequences(void)
{
    for (size_t i = 0u; i < FAKE_HID_RUNS; i++) {
        const fake_hid_run_vec_t *w = &k_hid_runs[i];
        hid_run_t r;
        reset_sink();
        TEST_ASSERT_EQUAL(HID_RUN_DONE, run(script(w->script_name), 0u, UINT32_MAX, &r));
        TEST_ASSERT_EQUAL_size_t_MESSAGE(w->n, s_nrec, w->script_name);
        for (size_t k = 0u; k < s_nrec; k++) {
            TEST_ASSERT_EQUAL_UINT32_MESSAGE(w->reports[k].t_ms, s_recs[k].t, w->script_name);
            uint8_t want[HID_REPORT_BYTES];
            hid_report_press(w->reports[k].mods, w->reports[k].usage, want);
            TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(want, s_recs[k].rep, HID_REPORT_BYTES,
                                                 w->script_name);
        }
        TEST_ASSERT_EQUAL_UINT32(s_nrec / 2u, r.keys);
    }
}

static void test_every_accepted_vector_is_paced(void)
{
    for (size_t i = 0u; i < FAKE_HID_SCRIPTS; i++) {
        const fake_hid_script_vec_t *v = &k_hid_scripts[i];
        if (v->verdict != HID_POLICY_OK) {
            continue;
        }
        hid_run_t r;
        reset_sink();
        TEST_ASSERT_EQUAL_MESSAGE(HID_RUN_DONE, run(v, 1000u, UINT32_MAX, &r), v->name);
        TEST_ASSERT_EQUAL_size_t_MESSAGE(2u * v->keys, s_nrec, v->name);
        for (size_t k = 0u; k < s_nrec; k++) {
            /* Presses and releases alternate; no press is all zeros. */
            TEST_ASSERT_EQUAL_MESSAGE(k % 2u == 1u, is_release(s_recs[k].rep), v->name);
        }
        assert_paced(v->name);
        /* The run takes the estimate, give or take the last period. */
        TEST_ASSERT_TRUE_MESSAGE(s_now - 1000u <= v->estimate_ms, v->name);
    }
}

static void test_abort_at_every_millisecond(void)
{
    const fake_hid_script_vec_t *v = script("every command");
    for (uint32_t at = 0u; at <= v->estimate_ms + 20u; at++) {
        hid_run_t r;
        reset_sink();
        hid_run_state_t st = run(v, 0u, at, &r);
        TEST_ASSERT_TRUE(st == HID_RUN_ABORTED || st == HID_RUN_DONE);
        TEST_ASSERT_TRUE(s_nrec > 0u);
        TEST_ASSERT_TRUE(is_release(s_recs[s_nrec - 1u].rep));
        assert_paced("abort");
        if (st == HID_RUN_ABORTED) {
            /* Exactly one report after the abort, within one period. */
            size_t after = 0u;
            for (size_t k = 0u; k < s_nrec; k++) {
                after += (s_recs[k].t >= at) ? 1u : 0u;
            }
            TEST_ASSERT_TRUE(after <= 1u);
            TEST_ASSERT_TRUE(s_now - at <= HID_POLICY_REPORT_MS);
        }
    }
}

static void test_abort_cuts_a_delay(void)
{
    const fake_hid_script_vec_t *v = script("every command"); /* KEY GUI+R, then DELAY 500 */
    hid_run_t r;
    reset_sink();
    TEST_ASSERT_EQUAL(HID_RUN_ABORTED, run(v, 0u, 100u, &r));
    TEST_ASSERT_EQUAL_size_t(3u, s_nrec); /* press, release, the abort's release */
    TEST_ASSERT_EQUAL_UINT32(100u, s_recs[2].t);
}

static void test_sink_failure_at_every_report(void)
{
    const fake_hid_script_vec_t *v = script("hello");
    for (size_t fail = 0u; fail < 2u * v->keys; fail++) {
        hid_run_t r;
        reset_sink();
        s_fail_at = fail;
        TEST_ASSERT_EQUAL(HID_RUN_FAILED, run(v, 0u, UINT32_MAX, &r));
        TEST_ASSERT_EQUAL_size_t(fail + 2u, s_nrec); /* up to the refused one, then a release */
        TEST_ASSERT_TRUE(is_release(s_recs[s_nrec - 1u].rep));
        TEST_ASSERT_EQUAL(HID_RUN_FAILED, hid_run_poll(&r, s_now + 1000u)); /* stays stopped */
        TEST_ASSERT_EQUAL_size_t(fail + 2u, s_nrec);
    }
}

static void test_trailing_delay_is_waited_out(void)
{
    static const char k[] = "# stark-hid v1\nTEXT a\nDELAY 100\n";
    hid_script_t s;
    hid_run_t r;
    reset_sink();
    TEST_ASSERT_EQUAL(HID_PARSE_OK, hid_script_parse(k, sizeof k - 1u, s_steps, CAP, &s));
    TEST_ASSERT_TRUE(hid_run_start(&r, k, &s, s_steps, sink, NULL, 0u));
    TEST_ASSERT_EQUAL(HID_RUN_RUNNING, hid_run_poll(&r, 0u));  /* press */
    TEST_ASSERT_EQUAL(HID_RUN_RUNNING, hid_run_poll(&r, 10u)); /* release */
    TEST_ASSERT_EQUAL_UINT32(10u, hid_run_wait_ms(&r, 10u));
    TEST_ASSERT_EQUAL(HID_RUN_RUNNING, hid_run_poll(&r, 20u)); /* the delay starts */
    TEST_ASSERT_EQUAL_UINT32(100u, hid_run_wait_ms(&r, 20u));
    TEST_ASSERT_EQUAL(HID_RUN_RUNNING, hid_run_poll(&r, 119u));
    TEST_ASSERT_EQUAL(HID_RUN_DONE, hid_run_poll(&r, 120u));
    TEST_ASSERT_EQUAL_UINT32(0u, hid_run_wait_ms(&r, 120u));
    TEST_ASSERT_EQUAL_size_t(2u, s_nrec);
    hid_run_abort(&r, 121u); /* no effect once done */
    TEST_ASSERT_EQUAL(HID_RUN_DONE, r.state);
    TEST_ASSERT_EQUAL_size_t(2u, s_nrec);
}

static void test_clock_wrap(void)
{
    const fake_hid_run_vec_t *w = &k_hid_runs[0];
    hid_run_t r;
    reset_sink();
    TEST_ASSERT_EQUAL(HID_RUN_DONE, run(script(w->script_name), 0xFFFFFFF0u, UINT32_MAX, &r));
    TEST_ASSERT_EQUAL_size_t(w->n, s_nrec);
    for (size_t k = 0u; k < s_nrec; k++) {
        TEST_ASSERT_EQUAL_UINT32(0xFFFFFFF0u + w->reports[k].t_ms, s_recs[k].t);
    }
}

static void test_refused_scripts_never_start(void)
{
    hid_run_t r;
    reset_sink();
    for (size_t i = 0u; i < FAKE_HID_SCRIPTS; i++) {
        const fake_hid_script_vec_t *v = &k_hid_scripts[i];
        if (v->verdict == HID_POLICY_OK) {
            continue;
        }
        hid_script_t s;
        (void)hid_script_parse(v->script, v->script_len, s_steps, CAP, &s);
        TEST_ASSERT_FALSE_MESSAGE(hid_run_start(&r, v->script, &s, s_steps, sink, NULL, 0u),
                                  v->name);
        TEST_ASSERT_EQUAL(HID_RUN_IDLE, hid_run_poll(&r, 100u));
    }
    /* An overflowed step array (300 TAB lines into 4 steps). */
    static char big[16 + 300 * 4];
    size_t n = 0u;
    memcpy(big, "# stark-hid v1\n", 15u);
    n = 15u;
    for (unsigned i = 0u; i < 300u; i++) {
        memcpy(big + n, "TAB\n", 4u);
        n += 4u;
    }
    hid_script_t s;
    TEST_ASSERT_EQUAL(HID_PARSE_OK, hid_script_parse(big, n, s_steps, 4u, &s));
    TEST_ASSERT_FALSE(hid_run_start(&r, big, &s, s_steps, sink, NULL, 0u));
    /* No sink, no buffer. */
    const fake_hid_script_vec_t *ok = script("hello");
    TEST_ASSERT_EQUAL(HID_PARSE_OK, hid_script_parse(ok->script, ok->script_len, s_steps, CAP, &s));
    TEST_ASSERT_FALSE(hid_run_start(&r, ok->script, &s, s_steps, NULL, NULL, 0u));
    TEST_ASSERT_FALSE(hid_run_start(&r, NULL, &s, s_steps, sink, NULL, 0u));
    TEST_ASSERT_EQUAL_size_t(0u, s_nrec);
}

static void test_state_strings(void)
{
    for (int st = HID_RUN_IDLE; st <= HID_RUN_FAILED; st++) {
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", hid_run_state_str((hid_run_state_t)st)));
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sequences);
    RUN_TEST(test_every_accepted_vector_is_paced);
    RUN_TEST(test_abort_at_every_millisecond);
    RUN_TEST(test_abort_cuts_a_delay);
    RUN_TEST(test_sink_failure_at_every_report);
    RUN_TEST(test_trailing_delay_is_waited_out);
    RUN_TEST(test_clock_wrap);
    RUN_TEST(test_refused_scripts_never_start);
    RUN_TEST(test_state_strings);
    return UNITY_END();
}
