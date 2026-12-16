/*
 * test_fw_update.c — the firmware update's state machine (TASKS.md STARK-1502 AC 1, ADR-0040 §2-3).
 * The full path IDLE → … → CONFIRMED and → ROLLED_BACK; every side exit (disarm, refused,
 * decline, apply failed) with its reason; the start from each boot state; and the whole
 * state × event table, so every event outside its one state is refused and leaves the state
 * alone — PENDING_VERIFY holds against everything but its own boot's verdict.
 */
#include <string.h>

#include "fw_update.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static fw_update_t s_u;
static fw_image_info_t s_info;

static void is(fw_state_t want)
{
    TEST_ASSERT_EQUAL_STRING(fw_state_str(want), fw_state_str(fw_update_state(&s_u)));
}

static void to_ready(void)
{
    memset(&s_info, 0, sizeof(s_info));
    strcpy(s_info.project, "stark-one");
    strcpy(s_info.version, "v2.0.0");
    s_info.size = 1234u;
    fw_update_boot(&s_u, FW_BOOT_NORMAL);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_arm(&s_u));
    is(FW_RECEIVING);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_staged(&s_u));
    is(FW_VERIFYING);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_verified(&s_u, FW_OK, &s_info));
    is(FW_READY);
}

static void test_happy_path_to_confirmed(void)
{
    to_ready();
    TEST_ASSERT_EQUAL_STRING("v2.0.0", s_u.image.version);
    TEST_ASSERT_EQUAL_UINT32(1234u, s_u.image.size);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_confirm(&s_u));
    is(FW_APPLYING);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_applied(&s_u, true));
    is(FW_PENDING_VERIFY);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_self_confirm(&s_u));
    is(FW_CONFIRMED);
    TEST_ASSERT_EQUAL(FW_WHY_NONE, fw_update_why(&s_u));
    TEST_ASSERT_EQUAL(FW_OK, fw_update_verdict(&s_u));
}

static void test_pending_to_rolled_back(void)
{
    to_ready();
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_confirm(&s_u));
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_applied(&s_u, true));
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_rollback(&s_u));
    is(FW_ROLLED_BACK);
}

static void test_side_exits_and_reasons(void)
{
    fw_update_boot(&s_u, FW_BOOT_NORMAL);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_arm(&s_u));
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_disarm(&s_u));
    is(FW_IDLE);
    TEST_ASSERT_EQUAL(FW_WHY_NONE, fw_update_why(&s_u));

    TEST_ASSERT_EQUAL(STARK_OK, fw_update_arm(&s_u));
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_staged(&s_u));
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_verified(&s_u, FW_REJ_SHA_MISMATCH, NULL));
    is(FW_IDLE);
    TEST_ASSERT_EQUAL(FW_WHY_REFUSED, fw_update_why(&s_u));
    TEST_ASSERT_EQUAL_STRING("sha-256 mismatch", fw_verdict_str(fw_update_verdict(&s_u)));

    /* Arming again clears the last reason. */
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_arm(&s_u));
    TEST_ASSERT_EQUAL(FW_WHY_NONE, fw_update_why(&s_u));
    TEST_ASSERT_EQUAL(FW_PENDING, fw_update_verdict(&s_u));

    to_ready();
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_decline(&s_u));
    is(FW_IDLE);
    TEST_ASSERT_EQUAL(FW_WHY_NONE, fw_update_why(&s_u));

    to_ready();
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_confirm(&s_u));
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_applied(&s_u, false));
    is(FW_IDLE);
    TEST_ASSERT_EQUAL(FW_WHY_APPLY_FAILED, fw_update_why(&s_u));
}

static void test_every_refusal_reason_returns_to_idle(void)
{
    for (int v = FW_REJ_BAD_MAGIC; v <= FW_REJ_TRAILING_DATA; v++) {
        fw_update_boot(&s_u, FW_BOOT_NORMAL);
        fw_update_arm(&s_u);
        fw_update_staged(&s_u);
        TEST_ASSERT_EQUAL(STARK_OK, fw_update_verified(&s_u, (fw_verdict_t)v, NULL));
        is(FW_IDLE);
        TEST_ASSERT_EQUAL(FW_WHY_REFUSED, fw_update_why(&s_u));
        TEST_ASSERT_EQUAL(v, fw_update_verdict(&s_u));
    }
}

static void test_verified_arguments(void)
{
    fw_update_boot(&s_u, FW_BOOT_NORMAL);
    fw_update_arm(&s_u);
    fw_update_staged(&s_u);
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, fw_update_verified(&s_u, FW_PENDING, NULL));
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, fw_update_verified(&s_u, FW_OK, NULL));
    is(FW_VERIFYING);
}

static void test_boot_states(void)
{
    fw_update_boot(&s_u, FW_BOOT_NORMAL);
    is(FW_IDLE);
    fw_update_boot(&s_u, FW_BOOT_PENDING);
    is(FW_PENDING_VERIFY);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_self_confirm(&s_u));
    is(FW_CONFIRMED);
    fw_update_boot(&s_u, FW_BOOT_ROLLED_BACK);
    is(FW_ROLLED_BACK);
    /* A later update starts from either outcome. */
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_arm(&s_u));
    is(FW_RECEIVING);
    fw_update_boot(&s_u, FW_BOOT_PENDING);
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_self_confirm(&s_u));
    TEST_ASSERT_EQUAL(STARK_OK, fw_update_arm(&s_u));
    is(FW_RECEIVING);
}

/* --- the state × event table ------------------------------------------------------------- */

enum {
    E_ARM,
    E_DISARM,
    E_STAGED,
    E_VERIFIED,
    E_DECLINE,
    E_CONFIRM,
    E_APPLIED,
    E_SELF,
    E_ROLLBACK,
    E_COUNT
};

static stark_err_t fire(int e)
{
    switch (e) {
        case E_ARM:
            return fw_update_arm(&s_u);
        case E_DISARM:
            return fw_update_disarm(&s_u);
        case E_STAGED:
            return fw_update_staged(&s_u);
        case E_VERIFIED:
            return fw_update_verified(&s_u, FW_OK, &s_info);
        case E_DECLINE:
            return fw_update_decline(&s_u);
        case E_CONFIRM:
            return fw_update_confirm(&s_u);
        case E_APPLIED:
            return fw_update_applied(&s_u, true);
        case E_SELF:
            return fw_update_self_confirm(&s_u);
        default:
            return fw_update_rollback(&s_u);
    }
}

/* Puts the machine in `s` through its real path. */
static void reach(fw_state_t s)
{
    switch (s) {
        case FW_IDLE:
            fw_update_boot(&s_u, FW_BOOT_NORMAL);
            break;
        case FW_RECEIVING:
            fw_update_boot(&s_u, FW_BOOT_NORMAL);
            fw_update_arm(&s_u);
            break;
        case FW_VERIFYING:
            reach(FW_RECEIVING);
            fw_update_staged(&s_u);
            break;
        case FW_READY:
            to_ready();
            break;
        case FW_APPLYING:
            to_ready();
            fw_update_confirm(&s_u);
            break;
        case FW_PENDING_VERIFY:
            reach(FW_APPLYING);
            fw_update_applied(&s_u, true);
            break;
        case FW_CONFIRMED:
            reach(FW_PENDING_VERIFY);
            fw_update_self_confirm(&s_u);
            break;
        case FW_ROLLED_BACK:
            reach(FW_PENDING_VERIFY);
            fw_update_rollback(&s_u);
            break;
    }
    is(s);
}

static void test_state_event_table(void)
{
    /* The one state each event is accepted in (E_ARM: three), and where it goes. */
    static const struct {
        fw_state_t from;
        int event;
        fw_state_t to;
    } ok[] = {
        {FW_IDLE, E_ARM, FW_RECEIVING},
        {FW_CONFIRMED, E_ARM, FW_RECEIVING},
        {FW_ROLLED_BACK, E_ARM, FW_RECEIVING},
        {FW_RECEIVING, E_DISARM, FW_IDLE},
        {FW_RECEIVING, E_STAGED, FW_VERIFYING},
        {FW_VERIFYING, E_VERIFIED, FW_READY},
        {FW_READY, E_DECLINE, FW_IDLE},
        {FW_READY, E_CONFIRM, FW_APPLYING},
        {FW_APPLYING, E_APPLIED, FW_PENDING_VERIFY},
        {FW_PENDING_VERIFY, E_SELF, FW_CONFIRMED},
        {FW_PENDING_VERIFY, E_ROLLBACK, FW_ROLLED_BACK},
    };
    unsigned accepted = 0;
    for (int s = FW_IDLE; s <= FW_ROLLED_BACK; s++) {
        for (int e = 0; e < E_COUNT; e++) {
            reach((fw_state_t)s);
            fw_state_t want = (fw_state_t)s;
            stark_err_t want_err = STARK_ERR_STATE;
            for (unsigned i = 0; i < sizeof(ok) / sizeof(ok[0]); i++) {
                if (ok[i].from == (fw_state_t)s && ok[i].event == e) {
                    want = ok[i].to;
                    want_err = STARK_OK;
                    accepted++;
                }
            }
            TEST_ASSERT_EQUAL(want_err, fire(e));
            is(want);
        }
    }
    TEST_ASSERT_EQUAL_UINT(sizeof(ok) / sizeof(ok[0]), accepted);
}

static void test_pending_verify_holds(void)
{
    reach(FW_PENDING_VERIFY);
    for (int e = 0; e < E_COUNT; e++) {
        if (e == E_SELF || e == E_ROLLBACK) {
            continue;
        }
        TEST_ASSERT_EQUAL(STARK_ERR_STATE, fire(e));
        is(FW_PENDING_VERIFY);
    }
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, fw_update_applied(&s_u, false));
    TEST_ASSERT_EQUAL(STARK_ERR_STATE, fw_update_verified(&s_u, FW_REJ_SHORT, NULL));
    is(FW_PENDING_VERIFY);
}

static void test_state_names(void)
{
    for (int a = FW_IDLE; a <= FW_ROLLED_BACK; a++) {
        TEST_ASSERT_NOT_EQUAL(0, strcmp("?", fw_state_str((fw_state_t)a)));
        for (int b = a + 1; b <= FW_ROLLED_BACK; b++) {
            TEST_ASSERT_NOT_EQUAL(0,
                                  strcmp(fw_state_str((fw_state_t)a), fw_state_str((fw_state_t)b)));
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_happy_path_to_confirmed);
    RUN_TEST(test_pending_to_rolled_back);
    RUN_TEST(test_side_exits_and_reasons);
    RUN_TEST(test_every_refusal_reason_returns_to_idle);
    RUN_TEST(test_verified_arguments);
    RUN_TEST(test_boot_states);
    RUN_TEST(test_state_event_table);
    RUN_TEST(test_pending_verify_holds);
    RUN_TEST(test_state_names);
    return UNITY_END();
}
