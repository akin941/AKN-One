/*
 * test_hid_session.c — the USB-HID session and its console lines (TASKS.md STARK-1205): every
 * transition over a fake port; a run that was not confirmed, a second run on one confirmation
 * and a run with no host refused; arming alone sends nothing; each end (done, key, unplug,
 * suspend, disarm) ends with a release report, the LED off and the stack uninstalled; the
 * stream hash against an independent decode (the generated US table); and no console line
 * carries the script's text.
 */
#include <string.h>

#include "fake_hid_vectors.h"
#include "hid_keymap.h"
#include "hid_log.h"
#include "hid_session.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

#define CAP 256u

typedef struct {
    stark_err_t install_err;
    hid_host_t host;
    unsigned installs;
    unsigned uninstalls;
    bool busy;
    unsigned busy_ons;
    size_t sent;       /* attempts */
    size_t delivered;  /* accepted by the host */
    size_t gone_after; /* the host goes away inside the send after this many (0: never) */
    hid_host_t gone_to;
    uint8_t last[HID_REPORT_BYTES];
    uint32_t hash; /* the host's decode of delivered presses */
} fake_port_t;

static fake_port_t s_fp;
static hid_step_t s_steps[CAP];
static hid_session_t s_s;

static stark_err_t f_install(void *ctx)
{
    fake_port_t *p = ctx;
    if (p->install_err == STARK_OK) {
        p->installs++;
    }
    return p->install_err;
}

static void f_uninstall(void *ctx)
{
    ((fake_port_t *)ctx)->uninstalls++;
}

static hid_host_t f_host(void *ctx)
{
    return ((fake_port_t *)ctx)->host;
}

/* The host's own decode, from the generated table (not hid_keymap). */
static void decode(fake_port_t *p, uint8_t mods, uint8_t usage)
{
    for (unsigned i = 0u; i < 95u; i++) {
        if (k_hid_ascii[i].usage == usage &&
            ((mods == 0u && !k_hid_ascii[i].shift) || (mods == 0x02u && k_hid_ascii[i].shift))) {
            p->hash = (p->hash ^ (uint8_t)(0x20u + i)) * 16777619u;
            return;
        }
    }
    if (mods == 0u && usage == 0x28u) {
        p->hash = (p->hash ^ (uint8_t)'\n') * 16777619u;
    } else if (mods == 0u && usage == 0x2Bu) {
        p->hash = (p->hash ^ (uint8_t)'\t') * 16777619u;
    } else {
        p->hash = (p->hash ^ 0x01u) * 16777619u;
        p->hash = (p->hash ^ mods) * 16777619u;
        p->hash = (p->hash ^ usage) * 16777619u;
    }
}

static bool f_send(void *ctx, const uint8_t report[HID_REPORT_BYTES])
{
    fake_port_t *p = ctx;
    p->sent++;
    memcpy(p->last, report, HID_REPORT_BYTES);
    if (p->gone_after != 0u && p->delivered >= p->gone_after) {
        p->host = p->gone_to; /* as a real host would: it vanishes during a transfer */
    }
    if (p->host != HID_HOST_MOUNTED) {
        return false;
    }
    p->delivered++;
    if (report[0] != 0u || report[2] != 0u) {
        decode(p, report[0], report[2]);
    }
    return true;
}

static void f_busy(void *ctx, bool on)
{
    fake_port_t *p = ctx;
    p->busy = on;
    p->busy_ons += on ? 1u : 0u;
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

static void fresh(void)
{
    memset(&s_fp, 0, sizeof s_fp);
    s_fp.hash = HID_HASH_OFFSET;
    hid_port_t port = {f_install, f_uninstall, f_host, f_send, f_busy, &s_fp};
    hid_session_init(&s_s, &port, s_steps, CAP);
}

static void load(const char *name)
{
    const fake_hid_script_vec_t *v = script(name);
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_load(&s_s, v->script, v->script_len));
}

static bool released(void)
{
    static const uint8_t zero[HID_REPORT_BYTES] = {0};
    return memcmp(s_fp.last, zero, HID_REPORT_BYTES) == 0;
}

/* Load, arm, mount, confirm, start at t=0. */
static void to_running(const char *name)
{
    fresh();
    load(name);
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_arm(&s_s));
    s_fp.host = HID_HOST_MOUNTED;
    TEST_ASSERT_EQUAL(HID_SES_READY, hid_session_tick(&s_s, 0u));
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_confirm(&s_s));
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_start(&s_s, 0u));
    TEST_ASSERT_EQUAL(HID_SES_RUNNING, s_s.state);
    TEST_ASSERT_TRUE(s_fp.busy);
}

static uint32_t run_until_idle(uint32_t from, uint32_t limit)
{
    uint32_t t = from;
    for (; t < limit && s_s.state == HID_SES_RUNNING; t++) {
        (void)hid_session_tick(&s_s, t);
    }
    return t;
}

static void assert_ended(hid_end_t end)
{
    TEST_ASSERT_EQUAL(HID_SES_IDLE, s_s.state);
    TEST_ASSERT_TRUE(released());
    TEST_ASSERT_FALSE(s_fp.busy);
    TEST_ASSERT_EQUAL_UINT(s_fp.installs, s_fp.uninstalls);
    hid_outcome_t o;
    TEST_ASSERT_TRUE(hid_session_take_outcome(&s_s, &o));
    TEST_ASSERT_EQUAL_STRING(hid_end_str(end), hid_end_str(o.end));
    TEST_ASSERT_FALSE(hid_session_take_outcome(&s_s, &o)); /* once */
}

static void test_full_run_and_stream_hash(void)
{
    static const char *names[] = {"hello", "every command", "all printable", "crlf"};
    for (size_t i = 0u; i < sizeof names / sizeof names[0]; i++) {
        to_running(names[i]);
        run_until_idle(0u, 100000u);
        hid_outcome_t o = s_s.outcome;
        assert_ended(HID_END_DONE);
        TEST_ASSERT_EQUAL_UINT32_MESSAGE(script(names[i])->keys, o.keys, names[i]);
        TEST_ASSERT_EQUAL_HEX32_MESSAGE(s_fp.hash, s_s.hash, names[i]);
        TEST_ASSERT_EQUAL_size_t(2u * o.keys, s_fp.delivered);
        TEST_ASSERT_EQUAL_UINT(1u, s_fp.busy_ons);
    }
}

static void test_arming_sends_nothing(void)
{
    fresh();
    load("hello");
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_arm(&s_s));
    for (uint32_t t = 0u; t < 1000u; t++) {
        s_fp.host = (t < 300u) ? HID_HOST_NONE : HID_HOST_MOUNTED;
        (void)hid_session_tick(&s_s, t);
    }
    TEST_ASSERT_EQUAL(HID_SES_READY, s_s.state);
    TEST_ASSERT_EQUAL_size_t(0u, s_fp.sent);
    TEST_ASSERT_FALSE(s_fp.busy);
    hid_session_disarm(&s_s, 1000u);
    TEST_ASSERT_EQUAL(HID_SES_IDLE, s_s.state);
    TEST_ASSERT_EQUAL_UINT(1u, s_fp.uninstalls);
    TEST_ASSERT_EQUAL_size_t(0u, s_fp.sent);
}

static void test_refusals(void)
{
    fresh();
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_arm(&s_s)); /* nothing loaded */
    load("DELAY 10001");                                       /* parses, policy refuses */
    TEST_ASSERT_EQUAL(HID_POLICY_DELAY, s_s.verdict);
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_arm(&s_s));
    load("REPEAT");
    TEST_ASSERT_EQUAL(HID_POLICY_INVALID, s_s.verdict);
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_arm(&s_s));
    TEST_ASSERT_EQUAL_UINT(0u, s_fp.installs);

    load("hello");
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_confirm(&s_s)); /* not armed */
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_arm(&s_s));
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_arm(&s_s)); /* armed already */
    const fake_hid_script_vec_t *v = script("hello");
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_load(&s_s, v->script, v->script_len));
    TEST_ASSERT_EQUAL(HID_SES_ARMED, hid_session_tick(&s_s, 0u));  /* no host */
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_confirm(&s_s)); /* no host: no confirm */
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_start(&s_s, 0u));
    s_fp.host = HID_HOST_MOUNTED;
    TEST_ASSERT_EQUAL(HID_SES_READY, hid_session_tick(&s_s, 1u));
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_start(&s_s, 1u)); /* not confirmed */
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_confirm(&s_s));
    s_fp.host = HID_HOST_NONE; /* the host goes: the confirmation goes with it */
    TEST_ASSERT_EQUAL(HID_SES_ARMED, hid_session_tick(&s_s, 2u));
    s_fp.host = HID_HOST_MOUNTED;
    TEST_ASSERT_EQUAL(HID_SES_READY, hid_session_tick(&s_s, 3u));
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_start(&s_s, 3u));
    TEST_ASSERT_EQUAL_size_t(0u, s_fp.sent);
}

static void test_one_run_per_confirmation(void)
{
    to_running("hello");
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_start(&s_s, 0u)); /* running */
    uint32_t t = run_until_idle(0u, 100000u);
    assert_ended(HID_END_DONE);
    size_t sent = s_fp.sent;
    /* Armed again for the same script: a new run needs a new confirmation. */
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_arm(&s_s));
    TEST_ASSERT_EQUAL(HID_SES_READY, hid_session_tick(&s_s, t));
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, hid_session_start(&s_s, t));
    TEST_ASSERT_EQUAL_size_t(sent, s_fp.sent);
    hid_session_disarm(&s_s, t);
}

static void test_install_failure(void)
{
    fresh();
    load("hello");
    s_fp.install_err = STARK_ERR_IO;
    TEST_ASSERT_EQUAL(STARK_ERR_IO, hid_session_arm(&s_s));
    TEST_ASSERT_EQUAL(HID_SES_IDLE, s_s.state);
    TEST_ASSERT_EQUAL_UINT(0u, s_fp.uninstalls);
    s_fp.install_err = STARK_OK;
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_arm(&s_s)); /* the script is still loaded */
    hid_session_disarm(&s_s, 0u);
}

static void test_abort_by_key_at_every_ms(void)
{
    for (uint32_t at = 0u; at < 300u; at++) {
        to_running("hello");
        uint32_t t = 0u;
        for (; t < at && s_s.state == HID_SES_RUNNING; t++) {
            (void)hid_session_tick(&s_s, t);
        }
        hid_session_abort(&s_s, t);
        run_until_idle(t, t + 50u);
        assert_ended(s_s.outcome.end == HID_END_DONE ? HID_END_DONE : HID_END_KEY);
    }
}

static void test_unplug_and_suspend(void)
{
    static const hid_host_t gone[] = {HID_HOST_NONE, HID_HOST_SUSPENDED};
    static const hid_end_t why[] = {HID_END_UNPLUG, HID_END_SUSPEND};
    for (unsigned g = 0u; g < 2u; g++) {
        for (uint32_t at = 1u; at < 200u; at += 7u) {
            to_running("hello");
            uint32_t t = 0u;
            for (; t < at; t++) {
                (void)hid_session_tick(&s_s, t);
            }
            s_fp.host = gone[g];
            run_until_idle(t, t + 50u);
            assert_ended(why[g]);
        }
    }
}

static void test_host_gone_inside_a_send(void)
{
    static const hid_host_t gone[] = {HID_HOST_NONE, HID_HOST_SUSPENDED};
    static const hid_end_t why[] = {HID_END_UNPLUG, HID_END_SUSPEND};
    for (unsigned g = 0u; g < 2u; g++) {
        to_running("hello");
        s_fp.gone_after = 7u;
        s_fp.gone_to = gone[g];
        run_until_idle(0u, 10000u);
        TEST_ASSERT_EQUAL_size_t(7u, s_fp.delivered);
        assert_ended(why[g]);
    }
}

static void test_disarm_while_running(void)
{
    to_running("every command");
    for (uint32_t t = 0u; t < 45u; t++) {
        (void)hid_session_tick(&s_s, t);
    }
    hid_session_disarm(&s_s, 45u);
    assert_ended(HID_END_DISARM);
}

static void test_console_lines_carry_no_text(void)
{
    static const char k[] = "# stark-hid v1\nTEXT ZQXJMARKER hunter2\nENTER\n";
    char line[128];
    fresh();
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_load(&s_s, k, sizeof k - 1u));
    hid_log_loaded(&s_s, line, sizeof line);
    TEST_ASSERT_NULL(strstr(line, "ZQXJ"));
    TEST_ASSERT_NULL(strstr(line, "hunter"));
    TEST_ASSERT_EQUAL_STRING_LEN("script lines=3 keys=19 est=380ms hash=0x", line, 40);
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_arm(&s_s));
    s_fp.host = HID_HOST_MOUNTED;
    (void)hid_session_tick(&s_s, 0u);
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_confirm(&s_s));
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_start(&s_s, 0u));
    run_until_idle(0u, 100000u);
    hid_outcome_t o;
    TEST_ASSERT_TRUE(hid_session_take_outcome(&s_s, &o));
    hid_log_outcome(&o, line, sizeof line);
    TEST_ASSERT_NULL(strstr(line, "ZQXJ"));
    TEST_ASSERT_EQUAL_STRING("run done keys=19 ms=370", line);

    o.end = HID_END_UNPLUG;
    o.line = 2u;
    hid_log_outcome(&o, line, sizeof line);
    TEST_ASSERT_EQUAL_STRING("run aborted line=2 keys=19 (unplug)", line);

    load("REPEAT");
    hid_log_loaded(&s_s, line, sizeof line);
    TEST_ASSERT_EQUAL_STRING("run refused: unknown command line 3", line);
    load("DELAY 10001");
    hid_log_loaded(&s_s, line, sizeof line);
    TEST_ASSERT_EQUAL_STRING("run refused: delay", line);
    TEST_ASSERT_EQUAL(STARK_OK, hid_session_load(&s_s, k, 5000u)); /* too big: size first */
    hid_log_loaded(&s_s, line, sizeof line);
    TEST_ASSERT_EQUAL_STRING("run refused: size", line);
    char tiny[8];
    TEST_ASSERT_EQUAL_size_t(7u, hid_log_loaded(&s_s, tiny, sizeof tiny));
}

static void test_reverse_keymap(void)
{
    for (unsigned c = 0x20u; c <= 0x7Eu; c++) {
        hid_key_t k;
        TEST_ASSERT_TRUE(hid_keymap_ascii((char)c, &k));
        char back = '\0';
        TEST_ASSERT_TRUE(hid_keymap_char(k.shift ? HID_MOD_SHIFT : 0u, k.usage, &back));
        TEST_ASSERT_EQUAL_CHAR((char)c, back);
    }
    char x = 'x';
    TEST_ASSERT_FALSE(hid_keymap_char(HID_MOD_CTRL, 0x04u, &x));
    TEST_ASSERT_FALSE(hid_keymap_char(HID_MOD_SHIFT, 0x2Cu, &x)); /* Shift+Space */
    TEST_ASSERT_FALSE(hid_keymap_char(0u, 0x28u, &x));            /* Enter */
    TEST_ASSERT_EQUAL_CHAR('x', x);
}

static void test_strings(void)
{
    for (int e = HID_END_NONE; e <= HID_END_DISARM; e++) {
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", hid_end_str((hid_end_t)e)));
    }
    for (int st = HID_SES_IDLE; st <= HID_SES_RUNNING; st++) {
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", hid_ses_state_str((hid_ses_state_t)st)));
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_full_run_and_stream_hash);
    RUN_TEST(test_arming_sends_nothing);
    RUN_TEST(test_refusals);
    RUN_TEST(test_one_run_per_confirmation);
    RUN_TEST(test_install_failure);
    RUN_TEST(test_abort_by_key_at_every_ms);
    RUN_TEST(test_unplug_and_suspend);
    RUN_TEST(test_host_gone_inside_a_send);
    RUN_TEST(test_disarm_while_running);
    RUN_TEST(test_console_lines_carry_no_text);
    RUN_TEST(test_reverse_keymap);
    RUN_TEST(test_strings);
    return UNITY_END();
}
