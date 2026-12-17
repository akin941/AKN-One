/*
 * test_app_catalog.c — host tests for the app registry helpers
 * (AKN-0019, AKN-0020): launcher order (fixed V1 category order, unknown
 * categories in registry order, titles within, stable), the header/app row
 * layout, lookup.
 */
#include "app_internal.h"
#include "unity.h"

#define APP(i, t, c)                                                                               \
    {                                                                                              \
        .id = (i), .title = (t), .category = (c)                                                   \
    }

static const akn_app_t a_about = APP("about", "About", "System");
static const akn_app_t a_input = APP("inputtest", "Input Test", "Lab");
static const akn_app_t a_display = APP("displaytest", "Display Test", "Lab");
static const akn_app_t a_buzzer = APP("buzzertest", "Buzzer Test", "Lab");
static const akn_app_t a_twin1 = APP("twin1", "Same", "Lab"); /* equal keys */
static const akn_app_t a_twin2 = APP("twin2", "Same", "Lab");
static const akn_app_t a_nocat = APP("nocat", "Zeta", NULL); /* NULL sorts as "" */

void setUp(void)
{}

void tearDown(void)
{}

void test_fixed_category_order_titles_sort_within(void)
{
    const akn_app_t *const reg[] = {&a_about, &a_input, &a_display, &a_buzzer};
    const akn_app_t *out[4];
    TEST_ASSERT_EQUAL_size_t(4, app_catalog_sort(reg, 4, out, 4));
    TEST_ASSERT_EQUAL_PTR(&a_about, out[0]);   /* System precedes unknown Lab */
    TEST_ASSERT_EQUAL_PTR(&a_buzzer, out[1]);  /* Lab: Buzzer Test */
    TEST_ASSERT_EQUAL_PTR(&a_display, out[2]); /* Lab: Display Test */
    TEST_ASSERT_EQUAL_PTR(&a_input, out[3]);   /* Lab: Input Test */

    const akn_app_t *const lab_first[] = {&a_input, &a_about, &a_buzzer};
    app_catalog_sort(lab_first, 3, out, 3);
    TEST_ASSERT_EQUAL_PTR(&a_about, out[0]); /* the fixed order wins over registry order */
    TEST_ASSERT_EQUAL_PTR(&a_buzzer, out[1]);
    TEST_ASSERT_EQUAL_PTR(&a_input, out[2]);
}

/* AKN-0020: the V1 categories keep their order whatever the registry order,
 * and all of them precede unknown categories; Developer is always last. */
void test_all_v1_categories_have_a_fixed_order(void)
{
    static const akn_app_t dev = APP("dev", "Dev", "Developer");
    static const akn_app_t tools = APP("tools", "Tools", "Tools");
    static const akn_app_t sys = APP("sys", "Sys", "System");
    static const akn_app_t net = APP("net", "Net", "Network");
    static const akn_app_t ir = APP("ir", "IR", "Infrared");
    static const akn_app_t nfc = APP("nfc", "NFC", "NFC/RFID");
    static const akn_app_t bt = APP("bt", "BT", "Bluetooth");
    static const akn_app_t wifi = APP("wifi", "WiFi", "WiFi");
    static const akn_app_t unknown = APP("x", "X", "Misc");
    const akn_app_t *const reg[] = {&unknown, &dev, &tools, &sys, &net,
                                    &ir,      &nfc, &bt,    &wifi};
    const akn_app_t *out[9];
    TEST_ASSERT_EQUAL_size_t(9, app_catalog_sort(reg, 9, out, 9));
    TEST_ASSERT_EQUAL_PTR(&wifi, out[0]);
    TEST_ASSERT_EQUAL_PTR(&bt, out[1]);
    TEST_ASSERT_EQUAL_PTR(&nfc, out[2]);
    TEST_ASSERT_EQUAL_PTR(&ir, out[3]);
    TEST_ASSERT_EQUAL_PTR(&net, out[4]);
    TEST_ASSERT_EQUAL_PTR(&sys, out[5]);
    TEST_ASSERT_EQUAL_PTR(&tools, out[6]);
    TEST_ASSERT_EQUAL_PTR(&dev, out[7]);
    TEST_ASSERT_EQUAL_PTR(&unknown, out[8]);
}

void test_equal_keys_keep_registry_order(void)
{
    const akn_app_t *const fwd[] = {&a_twin1, &a_about, &a_twin2};
    const akn_app_t *const rev[] = {&a_twin2, &a_about, &a_twin1};
    const akn_app_t *out[3];
    app_catalog_sort(fwd, 3, out, 3);
    TEST_ASSERT_EQUAL_PTR(&a_about, out[0]); /* System is fixed before unknown Lab */
    TEST_ASSERT_EQUAL_PTR(&a_twin1, out[1]);
    TEST_ASSERT_EQUAL_PTR(&a_twin2, out[2]);
    app_catalog_sort(rev, 3, out, 3);
    TEST_ASSERT_EQUAL_PTR(&a_about, out[0]);
    TEST_ASSERT_EQUAL_PTR(&a_twin2, out[1]);
    TEST_ASSERT_EQUAL_PTR(&a_twin1, out[2]);
}

void test_null_category_groups_as_empty_in_registry_order(void)
{
    const akn_app_t *const reg[] = {&a_about, &a_nocat};
    const akn_app_t *out[2];
    app_catalog_sort(reg, 2, out, 2);
    TEST_ASSERT_EQUAL_PTR(&a_about, out[0]);
    TEST_ASSERT_EQUAL_PTR(&a_nocat, out[1]);
    const akn_app_t *const rev[] = {&a_nocat, &a_about};
    app_catalog_sort(rev, 2, out, 2);
    TEST_ASSERT_EQUAL_PTR(&a_about, out[0]);
    TEST_ASSERT_EQUAL_PTR(&a_nocat, out[1]);
}

void test_empty_and_single_registries(void)
{
    const akn_app_t *out[1] = {NULL};
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_sort(NULL, 0, out, 1));
    const akn_app_t *const one[] = {&a_about};
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_sort(one, 0, out, 1));
    TEST_ASSERT_EQUAL_size_t(1, app_catalog_sort(one, 1, out, 1));
    TEST_ASSERT_EQUAL_PTR(&a_about, out[0]);
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_sort(one, 1, NULL, 1));
    TEST_ASSERT_NULL(app_catalog_find(one, 0, "about")); /* empty registry */
}

void test_output_is_limited_to_max(void)
{
    const akn_app_t *const reg[] = {&a_about, &a_input, &a_display};
    const akn_app_t *out[2];
    TEST_ASSERT_EQUAL_size_t(2, app_catalog_sort(reg, 3, out, 2));
    TEST_ASSERT_EQUAL_PTR(&a_about, out[0]); /* the first two, sorted */
    TEST_ASSERT_EQUAL_PTR(&a_input, out[1]);
}

void test_layout_puts_a_header_before_each_category(void)
{
    const akn_app_t *const reg[] = {&a_about, &a_input, &a_display, &a_nocat};
    const akn_app_t *sorted[4];
    app_catalog_sort(reg, 4, sorted, 4);
    app_catalog_row_t rows[8];
    TEST_ASSERT_EQUAL_size_t(7, app_catalog_layout(sorted, 4, rows, 8));
    TEST_ASSERT_EQUAL_STRING("System", rows[0].header);
    TEST_ASSERT_NULL(rows[0].app);
    TEST_ASSERT_EQUAL_PTR(&a_about, rows[1].app);
    TEST_ASSERT_NULL(rows[1].header);
    TEST_ASSERT_EQUAL_STRING("Lab", rows[2].header);
    TEST_ASSERT_EQUAL_PTR(&a_display, rows[3].app);
    TEST_ASSERT_EQUAL_PTR(&a_input, rows[4].app);
    TEST_ASSERT_EQUAL_STRING("", rows[5].header); /* the NULL category */
    TEST_ASSERT_EQUAL_PTR(&a_nocat, rows[6].app);
}

void test_layout_limits_and_empty(void)
{
    const akn_app_t *const sorted[] = {&a_about, &a_input};
    app_catalog_row_t rows[4];
    TEST_ASSERT_EQUAL_size_t(1, app_catalog_layout(sorted, 2, rows, 1)); /* header only */
    TEST_ASSERT_EQUAL_size_t(3, app_catalog_layout(sorted, 2, rows, 3)); /* hdr, app, hdr */
    TEST_ASSERT_NULL(rows[2].app);
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_layout(sorted, 0, rows, 4));
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_layout(NULL, 2, rows, 4));
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_layout(sorted, 2, NULL, 4));
}

void test_find_by_id_including_not_found(void)
{
    const akn_app_t *const reg[] = {&a_about, &a_input, &a_display};
    TEST_ASSERT_EQUAL_PTR(&a_input, app_catalog_find(reg, 3, "inputtest"));
    TEST_ASSERT_EQUAL_PTR(&a_about, app_catalog_find(reg, 3, "about"));
    TEST_ASSERT_NULL(app_catalog_find(reg, 3, "nope"));
    TEST_ASSERT_NULL(app_catalog_find(reg, 3, "About")); /* ids are case-sensitive */
    TEST_ASSERT_NULL(app_catalog_find(reg, 3, "input")); /* no prefix matching */
    TEST_ASSERT_NULL(app_catalog_find(reg, 3, NULL));
    TEST_ASSERT_NULL(app_catalog_find(NULL, 3, "about"));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_fixed_category_order_titles_sort_within);
    RUN_TEST(test_all_v1_categories_have_a_fixed_order);
    RUN_TEST(test_equal_keys_keep_registry_order);
    RUN_TEST(test_null_category_groups_as_empty_in_registry_order);
    RUN_TEST(test_empty_and_single_registries);
    RUN_TEST(test_output_is_limited_to_max);
    RUN_TEST(test_layout_puts_a_header_before_each_category);
    RUN_TEST(test_layout_limits_and_empty);
    RUN_TEST(test_find_by_id_including_not_found);
    return UNITY_END();
}
