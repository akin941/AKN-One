/*
 * test_err.c — host unit test for akn_err_str()
 * Compiles with the host test harness (AKN-0005).
 */
#include "akn_err.h"
#include "unity.h"
#include <string.h>

void test_akn_err_str_all_codes_non_null(void)
{
    for (int i = AKN_OK; i <= AKN_ERR_CANCELLED; i++) {
        const char *s = akn_err_str((akn_err_t)i);
        TEST_ASSERT_NOT_NULL_MESSAGE(s, "akn_err_str returned NULL");
        TEST_ASSERT_GREATER_THAN_INT_MESSAGE(0, (int)strlen(s),
                                             "akn_err_str returned empty string");
    }
}

void test_akn_err_str_all_codes_distinct(void)
{
    const char *strings[AKN_ERR_CANCELLED + 1];
    for (int i = AKN_OK; i <= AKN_ERR_CANCELLED; i++) {
        strings[i] = akn_err_str((akn_err_t)i);
    }

    for (int i = AKN_OK; i <= AKN_ERR_CANCELLED; i++) {
        for (int j = i + 1; j <= AKN_ERR_CANCELLED; j++) {
            /* strcmp returns 0 when equal, so test for != 0 */
            TEST_ASSERT_NOT_EQUAL(0, strcmp(strings[i], strings[j]));
        }
    }
}

void test_akn_err_str_known_values(void)
{
    TEST_ASSERT_EQUAL_STRING("OK", akn_err_str(AKN_OK));
    TEST_ASSERT_EQUAL_STRING("Invalid argument", akn_err_str(AKN_ERR_INVALID_ARG));
    TEST_ASSERT_EQUAL_STRING("Out of memory", akn_err_str(AKN_ERR_NO_MEM));
    TEST_ASSERT_EQUAL_STRING("Timeout", akn_err_str(AKN_ERR_TIMEOUT));
    TEST_ASSERT_EQUAL_STRING("Not found", akn_err_str(AKN_ERR_NOT_FOUND));
    TEST_ASSERT_EQUAL_STRING("Not supported", akn_err_str(AKN_ERR_NOT_SUPPORTED));
    TEST_ASSERT_EQUAL_STRING("Busy", akn_err_str(AKN_ERR_BUSY));
    TEST_ASSERT_EQUAL_STRING("I/O error", akn_err_str(AKN_ERR_IO));
    TEST_ASSERT_EQUAL_STRING("Invalid state", akn_err_str(AKN_ERR_STATE));
    TEST_ASSERT_EQUAL_STRING("No space", akn_err_str(AKN_ERR_NO_SPACE));
    TEST_ASSERT_EQUAL_STRING("Cancelled", akn_err_str(AKN_ERR_CANCELLED));
}

/* Unity requires setUp and tearDown functions */
void setUp(void)
{}

void tearDown(void)
{}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_akn_err_str_all_codes_non_null);
    RUN_TEST(test_akn_err_str_all_codes_distinct);
    RUN_TEST(test_akn_err_str_known_values);
    return UNITY_END();
}