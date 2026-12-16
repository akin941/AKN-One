/*
 * test_lf_mod.c — the LF lab module's owner decision (TASKS.md STARK-1104, ADR-0035 §2): a
 * present module is claimed with both wiring bits, its transport opened and LF125 / ONEWIRE
 * confirmed; a held lease that goes stale is let go with both bits withdrawn; a claim or an open
 * that fails is reported once and not retried until the module changes; other modules and
 * providers are ignored.
 */
#include <string.h>

#include "lf_mod.h"
#include "unity.h"

typedef struct {
    stark_module_entry_t e[STARK_MODULE_ENTRIES];
    size_t n;
    stark_err_t claim_err;
    stark_err_t open_err;
    bool line_high;
    bool lease_ok;
    unsigned claims, releases, opens, closes;
    uint8_t claimed_slot;
    uint32_t caps; /* the confirmed word */
    unsigned logs[3];
    unsigned last_a, last_b;
} world_t;

static world_t w;
static lf_mod_t m;

static size_t io_list(void *ctx, stark_module_entry_t *out, size_t max)
{
    (void)ctx;
    size_t n = w.n < max ? w.n : max;
    memcpy(out, w.e, n * sizeof out[0]);
    return w.n;
}
static stark_err_t io_claim(void *ctx, uint8_t slot, stark_module_lease_t *out)
{
    (void)ctx;
    w.claims++;
    if (w.claim_err != STARK_OK) {
        return w.claim_err;
    }
    w.claimed_slot = slot;
    out->slot = slot;
    out->gen = 7u;
    return STARK_OK;
}
static void io_release(void *ctx, const stark_module_lease_t *l)
{
    (void)ctx;
    (void)l;
    w.releases++;
}
static bool io_lease_valid(void *ctx, const stark_module_lease_t *l)
{
    (void)ctx;
    return w.lease_ok && l->gen == 7u;
}
static stark_err_t io_open(void *ctx, const stark_module_lease_t *l)
{
    (void)ctx;
    (void)l;
    w.opens++;
    return w.open_err;
}
static void io_close(void *ctx)
{
    (void)ctx;
    w.closes++;
}
static bool io_line(void *ctx)
{
    (void)ctx;
    return w.line_high;
}
static void io_confirm(void *ctx, uint32_t caps, bool present)
{
    (void)ctx;
    w.caps = present ? (w.caps | caps) : (w.caps & ~caps);
}
static void io_log(void *ctx, lf_mod_log_t what, unsigned a, unsigned b)
{
    (void)ctx;
    w.logs[what]++;
    w.last_a = a;
    w.last_b = b;
}

static const lf_mod_io_t k_io = {io_list,  io_claim, io_release, io_lease_valid, io_open,
                                 io_close, io_line,  io_confirm, io_log,         NULL};

static void slot(size_t i, uint8_t s, stark_module_state_t st, uint32_t declared, bool unsup)
{
    memset(&w.e[i], 0, sizeof w.e[i]);
    w.e[i].kind = STARK_MODULE_SLOT;
    w.e[i].slot = s;
    w.e[i].state = st;
    w.e[i].declared = declared;
    w.e[i].unsupported = unsup;
}

#define LF_DESC (STARK_CAP_LF125 | STARK_CAP_ONEWIRE | STARK_CAP_MOD_SPI | STARK_CAP_MOD_IRQ)
#define LF_BITS (STARK_CAP_LF125 | STARK_CAP_ONEWIRE)

void setUp(void)
{
    memset(&w, 0, sizeof w);
    w.lease_ok = true;
    w.line_high = true;
    w.n = 2;
    slot(0, 0, STARK_MODULE_ABSENT, 0, false);
    slot(1, 1, STARK_MODULE_ABSENT, 0, false);
    lf_mod_init(&m, &k_io);
}
void tearDown(void)
{}

static void test_nothing_present(void)
{
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL(0u, w.claims);
    TEST_ASSERT_FALSE(lf_mod_held(&m));
}

static void test_present_is_claimed_and_confirmed(void)
{
    slot(0, 0, STARK_MODULE_KNOWN, LF_DESC, false);
    TEST_ASSERT_TRUE(lf_mod_refresh(&m));
    TEST_ASSERT_TRUE(lf_mod_held(&m));
    TEST_ASSERT_EQUAL(1u, w.claims);
    TEST_ASSERT_EQUAL(1u, w.opens);
    TEST_ASSERT_EQUAL_HEX32(LF_BITS, w.caps);
    TEST_ASSERT_EQUAL(1u, w.logs[LF_MOD_LOG_READY]);
    TEST_ASSERT_EQUAL(1u, w.last_b);
    /* A second change with the lease still valid changes nothing. */
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL(1u, w.claims);
}

static void test_line_held_low_confirms_only_the_reader(void)
{
    w.line_high = false;
    slot(0, 0, STARK_MODULE_KNOWN, LF_DESC, false);
    TEST_ASSERT_TRUE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL_HEX32(STARK_CAP_LF125, w.caps);
    TEST_ASSERT_EQUAL(0u, w.last_b);
}

static void test_stale_lease_is_let_go(void)
{
    slot(0, 0, STARK_MODULE_KNOWN, LF_DESC, false);
    (void)lf_mod_refresh(&m);
    w.lease_ok = false;
    slot(0, 0, STARK_MODULE_ABSENT, 0, false);
    TEST_ASSERT_TRUE(lf_mod_refresh(&m));
    TEST_ASSERT_FALSE(lf_mod_held(&m));
    TEST_ASSERT_EQUAL(1u, w.closes);
    TEST_ASSERT_EQUAL(1u, w.releases);
    TEST_ASSERT_EQUAL_HEX32(0u, w.caps);
    TEST_ASSERT_EQUAL(1u, w.logs[LF_MOD_LOG_LOST]);
    /* Plugged back in: claimed again. */
    w.lease_ok = true;
    slot(0, 0, STARK_MODULE_KNOWN, LF_DESC, false);
    TEST_ASSERT_TRUE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL(2u, w.claims);
}

static void test_other_modules_are_ignored(void)
{
    slot(0, 0, STARK_MODULE_KNOWN, STARK_CAP_SUBGHZ | STARK_CAP_MOD_SPI | STARK_CAP_MOD_IRQ, false);
    slot(1, 1, STARK_MODULE_GENERIC, LF_DESC, true);
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    slot(1, 1, STARK_MODULE_CONFLICT, LF_DESC, false);
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    w.e[1].kind = STARK_MODULE_BUS;
    w.e[1].state = STARK_MODULE_KNOWN;
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL(0u, w.claims);
}

static void test_failed_open_is_reported_once(void)
{
    w.open_err = STARK_ERR_IO;
    slot(0, 0, STARK_MODULE_KNOWN, LF_DESC, false);
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL(1u, w.releases); /* the claim is given back */
    TEST_ASSERT_EQUAL(1u, w.logs[LF_MOD_LOG_FAIL]);
    TEST_ASSERT_EQUAL((unsigned)STARK_ERR_IO, w.last_b);
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL(1u, w.claims); /* not retried */
    /* The module leaves and a working one arrives: tried afresh. */
    slot(0, 0, STARK_MODULE_ABSENT, 0, false);
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    w.open_err = STARK_OK;
    slot(0, 0, STARK_MODULE_KNOWN, LF_DESC, false);
    TEST_ASSERT_TRUE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL_HEX32(LF_BITS, w.caps);
}

static void test_failed_claim_is_reported(void)
{
    w.claim_err = STARK_ERR_BUSY;
    slot(0, 0, STARK_MODULE_KNOWN, LF_DESC, false);
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
    TEST_ASSERT_EQUAL(0u, w.opens);
    TEST_ASSERT_EQUAL(0u, w.releases);
    TEST_ASSERT_EQUAL((unsigned)STARK_ERR_BUSY, w.last_b);
}

static void test_list_longer_than_table_is_bounded(void)
{
    w.n = 99; /* a misbehaving list: never read past the table */
    TEST_ASSERT_FALSE(lf_mod_refresh(&m));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_nothing_present);
    RUN_TEST(test_present_is_claimed_and_confirmed);
    RUN_TEST(test_line_held_low_confirms_only_the_reader);
    RUN_TEST(test_stale_lease_is_let_go);
    RUN_TEST(test_other_modules_are_ignored);
    RUN_TEST(test_failed_open_is_reported_once);
    RUN_TEST(test_failed_claim_is_reported);
    RUN_TEST(test_list_longer_than_table_is_bounded);
    return UNITY_END();
}
