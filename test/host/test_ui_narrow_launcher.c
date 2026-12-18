/*
 * test_ui_narrow_launcher.c — the two-level launcher (AKN-0026) with the full
 * 34-app product registry on the 240x240 breadboard-kit panel: eight
 * category rows with available-app counts at the top level, each category's
 * app list in priority order (WiFi six rows, Bluetooth one, ...), BACK back
 * to the categories with the category selection kept, and BACK from an app
 * to its category list with the app row kept. No app is opened beyond the
 * stub screen: this is the launcher's own acceptance render suite.
 */
#include <stdio.h>
#include <string.h>
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "unity.h"

static int s_starts, s_stops;
static akn_screen_t s_app_screen;

static void app_render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    gfx_fill(s, s->clip, AKN_THEME_BG);
}

static akn_err_t app_start(void **state)
{
    (void)state;
    s_starts++;
    return AKN_OK;
}

static void app_stop(void *state)
{
    (void)state;
    s_stops++;
}

static akn_screen_t *app_screen(void *state)
{
    (void)state;
    return &s_app_screen;
}

#define APP(sym, id_, title_, cat_)                                                               \
    static const akn_app_t sym = {.id = id_,                                                     \
                                    .title = title_,                                               \
                                    .category = cat_,                                              \
                                    .on_start = app_start,                                         \
                                    .on_stop = app_stop,                                           \
                                    .screen = app_screen}

/* Registry order deliberately scrambled: the catalog owns category and
 * priority order, not main/app_registry.c. */
APP(k_hello, "hello", "Hello", "Developer");
APP(k_gpio, "gpio", "GPIO", "Tools");
APP(k_wifi, "wifi", "WiFi: Survey", "WiFi");
APP(k_about, "about", "About", "System");
APP(k_ble, "ble", "BLE: Scanner/Spam", "Bluetooth");
APP(k_lf, "lf", "RFID/1-Wire", "NFC/RFID");
APP(k_pmkid, "pmkid", "WiFi: PMKID/Handshake", "WiFi");
APP(k_storage, "storage", "Storage", "System");
APP(k_ir, "ir", "IR", "Infrared");
APP(k_subghz, "subghz", "Sub-GHz", "Tools");
APP(k_eviltwin, "eviltwin", "WiFi: Evil Twin", "WiFi");
APP(k_settings, "settings", "Settings", "System");
APP(k_nfc, "nfc", "NFC", "NFC/RFID");
APP(k_uart, "uart", "UART", "Tools");
APP(k_beacon, "beacon", "WiFi: Beacon/Probe", "WiFi");
APP(k_diag, "diagnostics", "Diagnostics", "System");
APP(k_nettool, "nettool", "Net: Toolkit", "Network");
APP(k_arpspoof, "arpspoof", "Net: ARP Spoof", "Network");
APP(k_dnsdhcp, "dnsdhcp", "Net: DNS/DHCP", "Network");
APP(k_webui, "webui", "Web: UI", "Network");
APP(k_node, "node", "Node: Link", "Network");
APP(k_i2c, "i2c", "I2C", "Tools");
APP(k_deauth, "deauth", "WiFi: Deauth", "WiFi");
APP(k_modules, "modules", "Modules", "System");
APP(k_spi, "spi", "SPI", "Tools");
APP(k_buzzertest, "buzzertest", "Buzzer Test", "Developer");
APP(k_selftest, "selftest", "Self-Test", "System");
APP(k_inputtest, "inputtest", "Input Test", "Developer");
APP(k_hid, "hid", "HID Keyboard", "System");
APP(k_fwupdate, "fwupdate", "Update firmware", "System");
APP(k_apptest, "apptest", "App Test", "Developer");
APP(k_displaytest, "displaytest", "Display Test", "Developer");
APP(k_crypto, "crypto", "Crypto", "Tools");
APP(k_wps, "wps", "WPS: PIN", "WiFi");

static const akn_app_t *const k_apps[] = {
    &k_hello, &k_gpio, &k_wifi, &k_about, &k_ble, &k_lf, &k_pmkid, &k_storage,
    &k_ir, &k_subghz, &k_eviltwin, &k_settings, &k_nfc, &k_uart, &k_beacon,
    &k_diag, &k_nettool, &k_arpspoof, &k_dnsdhcp, &k_webui, &k_node, &k_i2c, &k_deauth, &k_modules, &k_spi, &k_buzzertest,
    &k_selftest, &k_inputtest, &k_hid, &k_fwupdate, &k_apptest, &k_displaytest,
    &k_crypto, &k_wps,
};

static bool s_ready;

void setUp(void)
{
    if (!s_ready) {
        hal_host_set_now_us(0);
        ui_port_narrow_begin();
        TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
        TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, sizeof k_apps / sizeof k_apps[0]));
        s_app_screen = (akn_screen_t){.name = "App", .on_render = app_render};
        akn_ui_tick();
        s_ready = true;
    }
}

void tearDown(void)
{
    (void)akn_ui_pop_to_root();
    akn_ui_tick();
}

static void press(akn_key_t k)
{
    ui_port_short(k);
    akn_ui_tick();
}

static void title_is(const char *screen, const char *title)
{
    ui_port_narrow_assert_text(screen, &gfx_font_mono16, AKN_THEME_TITLE_X, 0, title,
                               AKN_THEME_STATUS_FG, AKN_THEME_STATUS_BG);
}

static void test_categories_wifi_and_bluetooth(void)
{
    ui_port_narrow_assert_inside("launcher", true);
    title_is("launcher", "AKN ONE");
    static const char *const cats[] = {"WiFi (6)",        "Bluetooth (1)", "NFC/RFID (2)",
                                       "Infrared (1)",    "Network (5)",   "System (8)",
                                       "Tools (6)",       "Developer (5)"};
    for (size_t i = 0; i < 8; i++) {
        ui_port_narrow_assert_row("launcher", i, AKN_THEME_TEXT_X, cats[i], NULL, i == 0, false);
    }

    /* Bluetooth: one-row list; BACK returns to the category list, selection kept. */
    press(AKN_KEY_DOWN);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=1 \"Bluetooth (1)\""));
    press(AKN_KEY_OK);
    title_is("bluetooth", "Bluetooth");
    ui_port_narrow_assert_row("bluetooth", 0, AKN_THEME_TEXT_X, "BLE: Scanner/Spam", NULL, true,
                              false);
    press(AKN_KEY_BACK);
    title_is("launcher", "AKN ONE");
    ui_port_narrow_assert_row("launcher", 1, AKN_THEME_TEXT_X, "Bluetooth (1)", NULL, true, false);

    /* WiFi: six rows in attack-first priority order. */
    press(AKN_KEY_UP);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=0 \"WiFi (6)\""));
    press(AKN_KEY_OK);
    title_is("wifi", "WiFi");
    ui_port_narrow_assert_inside("wifi", true);
    ui_port_narrow_assert_row("wifi", 0, AKN_THEME_TEXT_X, "WiFi: Deauth", NULL, true, false);
    ui_port_narrow_assert_row("wifi", 1, AKN_THEME_TEXT_X, "WiFi: Beacon/Probe", NULL, false, false);
    ui_port_narrow_assert_row("wifi", 2, AKN_THEME_TEXT_X, "WiFi: Evil Twin", NULL, false, false);
    ui_port_narrow_assert_row("wifi", 3, AKN_THEME_TEXT_X, "WiFi: PMKID/Handshake", NULL, false,
                              false);
    ui_port_narrow_assert_row("wifi", 4, AKN_THEME_TEXT_X, "WiFi: Survey", NULL, false, false);
    ui_port_narrow_assert_row("wifi", 5, AKN_THEME_TEXT_X, "WPS: PIN", NULL, false, false);

    /* App exit returns to the category list with the app row selected, and
     * OK launches it again without moving. */
    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=2 \"WiFi: Evil Twin\""));
    ui_port_reset_records();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: start eviltwin"));
    TEST_ASSERT_EQUAL_INT(1, s_starts);
    press(AKN_KEY_BACK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop eviltwin"));
    TEST_ASSERT_EQUAL_INT(1, s_stops);
    title_is("wifi", "WiFi");
    ui_port_narrow_assert_row("wifi", 2, AKN_THEME_TEXT_X, "WiFi: Evil Twin", NULL, true, false);

    ui_port_reset_records();
    press(AKN_KEY_OK);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: start eviltwin"));
    TEST_ASSERT_EQUAL_INT(2, s_starts);
    press(AKN_KEY_BACK);
    TEST_ASSERT_EQUAL_INT(2, s_stops);

    /* BACK from the category list returns to the categories with WiFi kept. */
    press(AKN_KEY_BACK);
    title_is("launcher", "AKN ONE");
    ui_port_narrow_assert_row("launcher", 0, AKN_THEME_TEXT_X, "WiFi (6)", NULL, true, false);
}

static void test_every_category_list_renders_in_priority_order(void)
{
    static const struct {
        const char *category;
        const char *title;
        const char *label;
        const char *rows[8];
        size_t count;
    } k_expected[] = {
        {"WiFi", "WiFi", "WiFi (6)", {"WiFi: Deauth", "WiFi: Beacon/Probe", "WiFi: Evil Twin",
                                      "WiFi: PMKID/Handshake", "WiFi: Survey", "WPS: PIN"}, 6},
        {"Bluetooth", "Bluetooth", "Bluetooth (1)", {"BLE: Scanner/Spam"}, 1},
        {"NFC/RFID", "NFC/RFID", "NFC/RFID (2)", {"NFC", "RFID/1-Wire"}, 2},
        {"Infrared", "Infrared", "Infrared (1)", {"IR"}, 1},
        {"Network", "Network", "Network (5)",
         {"Net: Toolkit", "Net: ARP Spoof", "Net: DNS/DHCP", "Web: UI", "Node: Link"}, 5},
        {"System", "System", "System (8)",
         {"Storage", "Settings", "Diagnostics", "Modules", "HID Keyboard", "Update firmware",
          "Self-Test", "About"}, 8},
        {"Tools", "Tools", "Tools (6)", {"Crypto", "Sub-GHz", "UART", "I2C", "SPI", "GPIO"}, 6},
        {"Developer", "Developer", "Developer (5)", {"App Test", "Buzzer Test", "Display Test",
                                                      "Hello", "Input Test"}, 5},
    };
    /* The previous test left the root categories open with WiFi selected. */
    for (size_t c = 0; c < 8; c++) {
        press(AKN_KEY_OK);
        title_is(k_expected[c].category, k_expected[c].title);
        ui_port_narrow_assert_inside(k_expected[c].category, true);
        for (size_t r = 0; r < k_expected[c].count; r++) {
            ui_port_narrow_assert_row(k_expected[c].category, r, AKN_THEME_TEXT_X,
                                      k_expected[c].rows[r], NULL, r == 0, false);
        }
        press(AKN_KEY_BACK);
        title_is("launcher", "AKN ONE");
        ui_port_narrow_assert_row("launcher", c, AKN_THEME_TEXT_X, k_expected[c].label, NULL, true,
                                  false);
        if (c + 1 < 8) {
            press(AKN_KEY_DOWN);
        }
    }
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_categories_wifi_and_bluetooth);
    RUN_TEST(test_every_category_list_renders_in_priority_order);
    return UNITY_END();
}
