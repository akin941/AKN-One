/*
 * test_ui_settings.c — the real Settings app on the host UI test port
 * (TASKS.md AKN-0205) over the real settings core and a fake NVS:
 * values in the right-aligned column, LEFT/RIGHT clamping with a buzz at
 * the limits, OK stepping forward with wrap, Restore defaults behind a
 * confirmation, and BACK committing what changed. The first frame is
 * pinned after inspection.
 */
#include <stdio.h>
#include "fake_nvs.h"
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_settings.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "unity.h"

extern const akn_app_t app_settings;
static const akn_app_t *const k_apps[] = {&app_settings};

void setUp(void)
{}
void tearDown(void)
{}

static void frame(void)
{
    akn_ui_tick();
}

static void key(akn_key_t k)
{
    ui_port_key(k, AKN_KEY_PRESS);
    ui_port_key(k, AKN_KEY_RELEASE);
    frame();
}

static void test_settings_app(void)
{
    hal_host_set_now_us(0);
    fake_nvs_reset();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_settings_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("settings"));
    frame();

    /* The opening frame: five values and Restore defaults (inspected, AKN-1302). */
    uint64_t h = ui_port_fb_hash();
    if (h != UINT64_C(0xa4f3f9909eea3975)) {
        (void)ui_port_dump_ppm("ui_settings.ppm");
        printf("settings frame hash 0x%016llx (see ui_settings.ppm)\n", (unsigned long long)h);
    }
    TEST_ASSERT_EQUAL_HEX64(UINT64_C(0xa4f3f9909eea3975), h);

    /* Brightness: RIGHT at the maximum is refused (buzz), LEFT steps down. */
    int rejects = ui_port_buzzer_rejects();
    key(AKN_KEY_RIGHT);
    TEST_ASSERT_EQUAL(rejects + 1, ui_port_buzzer_rejects());
    key(AKN_KEY_LEFT);
    key(AKN_KEY_LEFT);
    TEST_ASSERT_EQUAL_UINT8(80, akn_settings_get(AKN_SET_BRIGHTNESS));
    TEST_ASSERT_TRUE(ui_port_log_contains("settings: brightness=80"));
    for (int i = 0; i < 10; i++) {
        key(AKN_KEY_LEFT);
    }
    TEST_ASSERT_EQUAL_UINT8(10, akn_settings_get(AKN_SET_BRIGHTNESS)); /* clamped */

    /* Volume: OK steps forward and wraps. */
    key(AKN_KEY_DOWN);
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_EQUAL_UINT8(0, akn_settings_get(AKN_SET_VOLUME)); /* High -> Off */

    /* Restore defaults: cancel changes nothing, OK restores and commits. */
    key(AKN_KEY_DOWN);
    key(AKN_KEY_DOWN);
    /* Screen off (AKN-1302): LEFT steps 2 min -> 1 min, RIGHT back. */
    key(AKN_KEY_DOWN);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=4 \"Screen off\""));
    key(AKN_KEY_LEFT);
    TEST_ASSERT_EQUAL_UINT8(1, akn_settings_get(AKN_SET_SCREEN_OFF));
    TEST_ASSERT_TRUE(ui_port_log_contains("settings: scroff=1"));
    key(AKN_KEY_RIGHT);
    TEST_ASSERT_EQUAL_UINT8(2, akn_settings_get(AKN_SET_SCREEN_OFF));
    key(AKN_KEY_DOWN);
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=5 \"Restore defaults\""));
    rejects = ui_port_buzzer_rejects();
    key(AKN_KEY_LEFT); /* not adjustable */
    TEST_ASSERT_EQUAL(rejects + 1, ui_port_buzzer_rejects());
    ui_port_short(AKN_KEY_OK);
    frame();
    ui_port_short(AKN_KEY_BACK);
    frame();
    TEST_ASSERT_EQUAL_UINT8(10, akn_settings_get(AKN_SET_BRIGHTNESS));
    ui_port_short(AKN_KEY_OK);
    frame();
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_EQUAL_UINT8(100, akn_settings_get(AKN_SET_BRIGHTNESS));
    TEST_ASSERT_EQUAL_UINT8(3, akn_settings_get(AKN_SET_VOLUME));
    /* Brightness, volume, and Screen off (changed and changed back: still written). */
    TEST_ASSERT_TRUE(ui_port_log_contains("settings: committed n=3"));

    /* A change, then BACK: committed to the store. */
    key(AKN_KEY_UP);
    key(AKN_KEY_UP);
    key(AKN_KEY_UP);
    key(AKN_KEY_LEFT); /* repeat: Normal -> Slow */
    ui_port_short(AKN_KEY_BACK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop settings"));
    uint8_t v = 9;
    TEST_ASSERT_TRUE(fake_nvs_value("repeat", &v));
    TEST_ASSERT_EQUAL_UINT8(0, v);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_settings_app);
    return UNITY_END();
}
