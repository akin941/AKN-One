/*
 * test_medium_select.c — the automatic medium-selection policy (TASKS.md
 * AKN-0002 AC 3, ADR-0050): SD first, internal-flash fallback only when no
 * card answers and no card has answered earlier.
 */
#include <stdbool.h>
#include "akn_err.h"
#include "medium_select_core.h"
#include "unity.h"

void setUp(void)
{}
void tearDown(void)
{}

static void test_sd_mount_wins(void)
{
    akn_medium_select_t s;
    akn_medium_select_init(&s);
    akn_medium_select_note_sd_result(&s, AKN_OK);
    TEST_ASSERT_TRUE(s.sd_seen);
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_OK, true));
}

static void test_no_card_falls_back_to_flash(void)
{
    akn_medium_select_t s;
    akn_medium_select_init(&s);
    akn_medium_select_note_sd_result(&s, AKN_ERR_NOT_FOUND);
    TEST_ASSERT_FALSE(s.sd_seen);
    TEST_ASSERT_TRUE(akn_medium_select_fallback(&s, AKN_ERR_NOT_FOUND, true));
    /* An SD bus failure before any card answered also falls back. */
    TEST_ASSERT_TRUE(akn_medium_select_fallback(&s, AKN_ERR_IO, true));
}

static void test_fallback_needs_flash_enabled(void)
{
    akn_medium_select_t s;
    akn_medium_select_init(&s);
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_ERR_NOT_FOUND, false));
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_ERR_IO, false));
}

static void test_unusable_card_does_not_fall_back(void)
{
    akn_medium_select_t s;
    akn_medium_select_init(&s);
    akn_medium_select_note_sd_result(&s, AKN_ERR_NOT_SUPPORTED);
    TEST_ASSERT_TRUE(s.sd_seen);
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_ERR_NOT_SUPPORTED, true));
    /* Pulled afterwards: still no silent switch to flash. */
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_ERR_NOT_FOUND, true));
}

static void test_removed_card_never_switches_to_flash(void)
{
    akn_medium_select_t s;
    akn_medium_select_init(&s);
    akn_medium_select_note_sd_result(&s, AKN_OK);
    /* card removed while mounted -> probe fails -> next mount attempt */
    akn_medium_select_note_sd_result(&s, AKN_ERR_NOT_FOUND);
    TEST_ASSERT_TRUE(s.sd_seen);
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_ERR_NOT_FOUND, true));
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_ERR_IO, true));
}

static void test_non_mount_errors_do_not_fall_back(void)
{
    akn_medium_select_t s;
    akn_medium_select_init(&s);
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_ERR_INVALID_ARG, true));
    TEST_ASSERT_FALSE(akn_medium_select_fallback(&s, AKN_ERR_STATE, true));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_sd_mount_wins);
    RUN_TEST(test_no_card_falls_back_to_flash);
    RUN_TEST(test_fallback_needs_flash_enabled);
    RUN_TEST(test_unusable_card_does_not_fall_back);
    RUN_TEST(test_removed_card_never_switches_to_flash);
    RUN_TEST(test_non_mount_errors_do_not_fall_back);
    return UNITY_END();
}
