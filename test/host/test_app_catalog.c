/*
 * test_app_catalog.c — host tests for the app registry helpers
 * (AKN-0019, AKN-0020, AKN-0026): launcher order (fixed V1 category order,
 * unknown categories in registry order, within-category id priority and
 * alphabetical unknown ids, stable), the two-level category rows and counts
 * (empty categories hidden, counts of available apps), apps in a category,
 * lookup.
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

/* AKN-0020, AKN-0026: the V1 categories keep their order whatever the registry
 * order, and all of them precede unknown categories; Developer is always last. */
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

/* AKN-0026: within a category the id priority table wins over titles and registry order. */
void test_priority_order_inside_wifi_and_system_and_tools(void)
{
    static const akn_app_t wifi = APP("wifi", "A WiFi: Survey", "WiFi");
    static const akn_app_t deauth = APP("deauth", "Z WiFi: Deauth", "WiFi");
    static const akn_app_t beacon = APP("beacon", "Y WiFi: Beacon/Probe", "WiFi");
    static const akn_app_t twin = APP("eviltwin", "X WiFi: Evil Twin", "WiFi");
    static const akn_app_t pmkid = APP("pmkid", "W WiFi: PMKID/Handshake", "WiFi");
    const akn_app_t *const wifi_reg[] = {&wifi, &pmkid, &twin, &beacon, &deauth};
    const akn_app_t *out[8];
    TEST_ASSERT_EQUAL_size_t(5, app_catalog_sort(wifi_reg, 5, out, 5));
    TEST_ASSERT_EQUAL_PTR(&deauth, out[0]);
    TEST_ASSERT_EQUAL_PTR(&beacon, out[1]);
    TEST_ASSERT_EQUAL_PTR(&twin, out[2]);
    TEST_ASSERT_EQUAL_PTR(&pmkid, out[3]);
    TEST_ASSERT_EQUAL_PTR(&wifi, out[4]);

    static const akn_app_t about = APP("about", "About", "System");
    static const akn_app_t storage = APP("storage", "Storage", "System");
    static const akn_app_t settings = APP("settings", "Settings", "System");
    static const akn_app_t diag = APP("diagnostics", "Diagnostics", "System");
    static const akn_app_t modules = APP("modules", "Modules", "System");
    static const akn_app_t hid = APP("hid", "HID Keyboard", "System");
    static const akn_app_t fw = APP("fwupdate", "Update firmware", "System");
    static const akn_app_t self = APP("selftest", "Self-Test", "System");
    const akn_app_t *const sys_reg[] = {&about, &self, &fw, &hid, &modules,
                                        &diag,  &settings, &storage};
    TEST_ASSERT_EQUAL_size_t(8, app_catalog_sort(sys_reg, 8, out, 8));
    TEST_ASSERT_EQUAL_PTR(&storage, out[0]);
    TEST_ASSERT_EQUAL_PTR(&settings, out[1]);
    TEST_ASSERT_EQUAL_PTR(&diag, out[2]);
    TEST_ASSERT_EQUAL_PTR(&modules, out[3]);
    TEST_ASSERT_EQUAL_PTR(&hid, out[4]);
    TEST_ASSERT_EQUAL_PTR(&fw, out[5]);
    TEST_ASSERT_EQUAL_PTR(&self, out[6]);
    TEST_ASSERT_EQUAL_PTR(&about, out[7]);

    static const akn_app_t crypto = APP("crypto", "Crypto", "Tools");
    static const akn_app_t subghz = APP("subghz", "Sub-GHz", "Tools");
    static const akn_app_t uart = APP("uart", "UART", "Tools");
    static const akn_app_t i2c = APP("i2c", "I2C", "Tools");
    static const akn_app_t spi = APP("spi", "SPI", "Tools");
    static const akn_app_t gpio = APP("gpio", "GPIO", "Tools");
    const akn_app_t *const tools_reg[] = {&gpio, &spi, &i2c, &uart, &subghz, &crypto};
    TEST_ASSERT_EQUAL_size_t(6, app_catalog_sort(tools_reg, 6, out, 6));
    TEST_ASSERT_EQUAL_PTR(&crypto, out[0]);
    TEST_ASSERT_EQUAL_PTR(&subghz, out[1]);
    TEST_ASSERT_EQUAL_PTR(&uart, out[2]);
    TEST_ASSERT_EQUAL_PTR(&i2c, out[3]);
    TEST_ASSERT_EQUAL_PTR(&spi, out[4]);
    TEST_ASSERT_EQUAL_PTR(&gpio, out[5]);
}

/* AKN-0037: Network priority is nettool, arpspoof, dnsdhcp, webui, node. */
void test_network_priority_places_webui_before_node(void)
{
    static const akn_app_t node = APP("node", "Node: Link", "Network");
    static const akn_app_t webui = APP("webui", "Web: UI", "Network");
    static const akn_app_t dns = APP("dnsdhcp", "Net: DNS/DHCP", "Network");
    static const akn_app_t arp = APP("arpspoof", "Net: ARP Spoof", "Network");
    static const akn_app_t tool = APP("nettool", "Net: Toolkit", "Network");
    const akn_app_t *const reg[] = {&node, &webui, &dns, &arp, &tool};
    const akn_app_t *out[5];
    TEST_ASSERT_EQUAL_size_t(5, app_catalog_sort(reg, 5, out, 5));
    TEST_ASSERT_EQUAL_PTR(&tool, out[0]);
    TEST_ASSERT_EQUAL_PTR(&arp, out[1]);
    TEST_ASSERT_EQUAL_PTR(&dns, out[2]);
    TEST_ASSERT_EQUAL_PTR(&webui, out[3]);
    TEST_ASSERT_EQUAL_PTR(&node, out[4]);
}

/* AKN-0026: unknown ids follow the priority table, alphabetically by title. */
void test_unknown_ids_follow_known_ones_alphabetically(void)
{
    static const akn_app_t z = APP("znew", "Zeta", "WiFi");
    static const akn_app_t a = APP("anew", "Alpha", "WiFi");
    static const akn_app_t deauth = APP("deauth", "Deauth", "WiFi");
    const akn_app_t *const reg[] = {&z, &a, &deauth};
    const akn_app_t *out[3];
    TEST_ASSERT_EQUAL_size_t(3, app_catalog_sort(reg, 3, out, 3));
    TEST_ASSERT_EQUAL_PTR(&deauth, out[0]);
    TEST_ASSERT_EQUAL_PTR(&a, out[1]);
    TEST_ASSERT_EQUAL_PTR(&z, out[2]);
}

/* Developer apps have no priority entry: alphabetical by title, whatever the id. */
void test_developer_is_alphabetical(void)
{
    static const akn_app_t hello = APP("hello", "Hello", "Developer");
    static const akn_app_t apptest = APP("apptest", "App Test", "Developer");
    static const akn_app_t input = APP("inputtest", "Input Test", "Developer");
    static const akn_app_t display = APP("displaytest", "Display Test", "Developer");
    static const akn_app_t buzzer = APP("buzzertest", "Buzzer Test", "Developer");
    const akn_app_t *const reg[] = {&hello, &input, &display, &buzzer, &apptest};
    const akn_app_t *out[5];
    TEST_ASSERT_EQUAL_size_t(5, app_catalog_sort(reg, 5, out, 5));
    TEST_ASSERT_EQUAL_PTR(&apptest, out[0]);
    TEST_ASSERT_EQUAL_PTR(&buzzer, out[1]);
    TEST_ASSERT_EQUAL_PTR(&display, out[2]);
    TEST_ASSERT_EQUAL_PTR(&hello, out[3]);
    TEST_ASSERT_EQUAL_PTR(&input, out[4]);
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

/* AKN-0026: top level = categories in fixed order, each with its app count. */
void test_categories_order_and_counts(void)
{
    static const akn_app_t wifi_a = APP("deauth", "Deauth", "WiFi");
    static const akn_app_t wifi_b = APP("wifi", "Survey", "WiFi");
    static const akn_app_t ble = APP("ble", "BLE", "Bluetooth");
    static const akn_app_t sys = APP("about", "About", "System");
    static const akn_app_t lab1 = APP("lab1", "Lab One", "Lab");
    static const akn_app_t lab2 = APP("lab2", "Lab Two", "Lab");
    const akn_app_t *const reg[] = {&lab1, &sys, &wifi_b, &ble, &lab2, &wifi_a};
    const akn_app_t *sorted[6];
    app_catalog_sort(reg, 6, sorted, 6);
    app_catalog_category_t cats[6];
    TEST_ASSERT_EQUAL_size_t(4, app_catalog_categories(sorted, 6, NULL, cats, 6));
    TEST_ASSERT_EQUAL_STRING("WiFi", cats[0].category);
    TEST_ASSERT_EQUAL_size_t(2, cats[0].app_count);
    TEST_ASSERT_EQUAL_STRING("Bluetooth", cats[1].category);
    TEST_ASSERT_EQUAL_size_t(1, cats[1].app_count);
    TEST_ASSERT_EQUAL_STRING("System", cats[2].category);
    TEST_ASSERT_EQUAL_size_t(1, cats[2].app_count);
    TEST_ASSERT_EQUAL_STRING("Lab", cats[3].category);
    TEST_ASSERT_EQUAL_size_t(2, cats[3].app_count);
}

/* AKN-0026: unavailable apps do not count; a category with none left is hidden. */
void test_categories_hide_empty_and_count_available(void)
{
    static const akn_app_t nfc = APP("nfc", "NFC", "NFC/RFID");
    static const akn_app_t lf = APP("lf", "RFID/1-Wire", "NFC/RFID");
    static const akn_app_t wifi1 = APP("deauth", "Deauth", "WiFi");
    static const akn_app_t wifi2 = APP("wifi", "Survey", "WiFi");
    const akn_app_t *const reg[] = {&wifi1, &nfc, &wifi2, &lf};
    const akn_app_t *sorted[4];
    app_catalog_sort(reg, 4, sorted, 4);
    /* nfc available, lf not; deauth not, wifi available */
    TEST_ASSERT_EQUAL_STRING("WiFi", sorted[0]->category);
    TEST_ASSERT_EQUAL_STRING("NFC/RFID", sorted[2]->category);
    const bool flags[4] = {false, true, true, false};
    app_catalog_category_t cats[4];
    TEST_ASSERT_EQUAL_size_t(2, app_catalog_categories(sorted, 4, flags, cats, 4));
    TEST_ASSERT_EQUAL_STRING("WiFi", cats[0].category);
    TEST_ASSERT_EQUAL_size_t(1, cats[0].app_count);
    TEST_ASSERT_EQUAL_STRING("NFC/RFID", cats[1].category);
    TEST_ASSERT_EQUAL_size_t(1, cats[1].app_count);

    const bool none[4] = {false, false, false, false};
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_categories(sorted, 4, none, cats, 4));

    const bool lf_only[4] = {false, false, false, true};
    TEST_ASSERT_EQUAL_size_t(1, app_catalog_categories(sorted, 4, lf_only, cats, 4));
    TEST_ASSERT_EQUAL_STRING("NFC/RFID", cats[0].category);
    TEST_ASSERT_EQUAL_size_t(1, cats[0].app_count);

    const bool all[4] = {true, true, true, true};
    TEST_ASSERT_EQUAL_size_t(2, app_catalog_categories(sorted, 4, all, cats, 4));
    TEST_ASSERT_EQUAL_size_t(2, cats[0].app_count);
    TEST_ASSERT_EQUAL_size_t(2, cats[1].app_count);
}

void test_categories_limits_and_empty(void)
{
    const akn_app_t *const reg[] = {&a_about, &a_input};
    const akn_app_t *sorted[2];
    app_catalog_sort(reg, 2, sorted, 2);
    app_catalog_category_t cats[2];
    TEST_ASSERT_EQUAL_size_t(1, app_catalog_categories(sorted, 2, NULL, cats, 1));
    TEST_ASSERT_EQUAL_STRING("System", cats[0].category);
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_categories(sorted, 0, NULL, cats, 2));
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_categories(NULL, 2, NULL, cats, 2));
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_categories(sorted, 2, NULL, NULL, 2));
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_categories(sorted, 2, NULL, cats, 0));
}

/* AKN-0026: a category's apps keep the priority order; NULL category is "". */
void test_in_category_priority_and_limits(void)
{
    static const akn_app_t beacon = APP("beacon", "Beacon", "WiFi");
    static const akn_app_t deauth = APP("deauth", "Deauth", "WiFi");
    static const akn_app_t wifi = APP("wifi", "Survey", "WiFi");
    const akn_app_t *const reg[] = {&wifi, &a_about, &beacon, &deauth, &a_nocat};
    const akn_app_t *sorted[5];
    app_catalog_sort(reg, 5, sorted, 5);
    const akn_app_t *out[3];
    TEST_ASSERT_EQUAL_size_t(3, app_catalog_in_category(sorted, 5, "WiFi", out, 3));
    TEST_ASSERT_EQUAL_PTR(&deauth, out[0]);
    TEST_ASSERT_EQUAL_PTR(&beacon, out[1]);
    TEST_ASSERT_EQUAL_PTR(&wifi, out[2]);
    TEST_ASSERT_EQUAL_size_t(2, app_catalog_in_category(sorted, 5, "WiFi", out, 2));
    const akn_app_t *one[1];
    TEST_ASSERT_EQUAL_size_t(1, app_catalog_in_category(sorted, 5, "", one, 1));
    TEST_ASSERT_EQUAL_PTR(&a_nocat, one[0]);
    const akn_app_t *none_cat[2];
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_in_category(sorted, 5, "Misc", none_cat, 2));
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_in_category(sorted, 5, "WiFi", NULL, 2));
    TEST_ASSERT_EQUAL_size_t(0, app_catalog_in_category(NULL, 5, "WiFi", none_cat, 2));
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
    RUN_TEST(test_priority_order_inside_wifi_and_system_and_tools);
    RUN_TEST(test_network_priority_places_webui_before_node);
    RUN_TEST(test_unknown_ids_follow_known_ones_alphabetically);
    RUN_TEST(test_developer_is_alphabetical);
    RUN_TEST(test_equal_keys_keep_registry_order);
    RUN_TEST(test_null_category_groups_as_empty_in_registry_order);
    RUN_TEST(test_empty_and_single_registries);
    RUN_TEST(test_output_is_limited_to_max);
    RUN_TEST(test_categories_order_and_counts);
    RUN_TEST(test_categories_hide_empty_and_count_available);
    RUN_TEST(test_categories_limits_and_empty);
    RUN_TEST(test_in_category_priority_and_limits);
    RUN_TEST(test_find_by_id_including_not_found);
    return UNITY_END();
}
