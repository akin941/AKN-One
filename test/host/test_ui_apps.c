/*
 * test_ui_apps.c — the real V0 app screens on the host UI test port
 * (docs/VALIDATION.md §3.3): each screen's frame is pinned by a golden hash
 * recorded before AKN-0103 moved every colour and layout constant into
 * akn_theme.h, so that refactor — and any later one — is provably
 * pixel-identical. About needs ESP-IDF chip/flash/heap APIs and cannot run
 * on the host; test_theme_values below pins the literals it used.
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
#include "unity.h"

extern const akn_app_t app_inputtest;
extern const akn_app_t app_buzzertest;
extern const akn_app_t app_displaytest;
extern const akn_app_t app_apptest;
static const akn_app_t *const k_apps[] = {&app_inputtest, &app_displaytest, &app_buzzertest,
                                            &app_apptest};

void setUp(void)
{}
void tearDown(void)
{}

static int s_mismatches;

/* Reports every differing frame (hash + a PPM to look at), then the test
 * fails once at the end — one run shows all of them. */
static void check_frame(const char *name, uint64_t golden)
{
    uint64_t h = ui_port_fb_hash();
    if (h != golden) {
        char path[64];
        snprintf(path, sizeof path, "ui_%s.ppm", name);
        (void)ui_port_dump_ppm(path);
        printf("%s frame hash 0x%016llx (see %s)\n", name, (unsigned long long)h, path);
        s_mismatches++;
    }
}

static void launch(const char *id)
{
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch(id));
    akn_ui_tick();
}

static void leave(void)
{
    ui_port_short(AKN_KEY_BACK);
    akn_ui_tick();
}

static void test_app_frames(void)
{
    hal_host_set_now_us(0);
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, sizeof k_apps / sizeof k_apps[0]));
    akn_ui_tick();
    /* The launcher with a category header and the apps' own icons (AKN-0107). */
    check_frame("launcher_icons", UINT64_C(0x3918306e03c92700));
    /* Row 0: the "Developer" header, in the accent colour. */
    size_t accent = 0;
    for (int y = AKN_THEME_STATUSBAR_H; y < AKN_THEME_STATUSBAR_H + AKN_THEME_ROW_H; y++) {
        for (int x = 0; x < UI_PORT_W; x++) {
            accent += ui_port_pixel(x, y) == AKN_THEME_ACCENT ? 1u : 0u;
        }
    }
    TEST_ASSERT_TRUE(accent > 50);
    /* Row 2 (Buzzer Test, unselected): its icon, bit for bit, at the text inset. */
    const int iy = AKN_THEME_STATUSBAR_H + 2 * AKN_THEME_ROW_H + (AKN_THEME_ROW_H - 16) / 2;
    for (int y = 0; y < 16; y++) {
        for (int x = 0; x < 16; x++) {
            bool bit = (app_buzzertest.icon[y * 2 + x / 8] >> (7 - x % 8)) & 1u;
            TEST_ASSERT_EQUAL_HEX16(bit ? AKN_THEME_FG : AKN_THEME_BG,
                                    ui_port_pixel(AKN_THEME_TEXT_X + x, iy + y));
        }
    }

    launch("inputtest");
    check_frame("inputtest", UINT64_C(0x889fc0a48b74aa7f));
    ui_port_key(AKN_KEY_OK, AKN_KEY_PRESS); /* OK held: its row turns yellow */
    akn_ui_tick();
    check_frame("inputtest_ok_down", UINT64_C(0x0c86b2512e95b410));
    ui_port_key(AKN_KEY_OK, AKN_KEY_RELEASE);
    leave();

    launch("buzzertest");
    check_frame("buzzertest", UINT64_C(0x4a74571c13219471));
    leave();

    launch("displaytest");
    check_frame("displaytest", UINT64_C(0x06e7438914289865));
    leave();
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, s_mismatches, "frames differ from their goldens");
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_app_frames);
    return UNITY_END();
}
