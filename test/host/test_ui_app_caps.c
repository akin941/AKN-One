/*
 * test_ui_app_caps.c — caps_required on the host UI port (TASKS.md AKN-0502,
 * AKN-0505): all, one and none of an app's capabilities present; a refused
 * launch leaves the launcher; an app with no requirement is unaffected; losing a
 * capability does not close a running app; the launcher dims and restores rows,
 * and moves a selection off a row that is dimmed, but only once no app covers it.
 * Frames pinned after inspection.
 */
#include <stdio.h>
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "unity.h"

#define CAP_A (1u << 0)
#define CAP_B (1u << 2)

static void render(akn_screen_t *self, gfx_surface_t *s)
{
    (void)self;
    (void)s;
}

static akn_screen_t s_screen = {.name = "t", .on_render = render};
static int s_starts;

static akn_err_t on_start(void **state)
{
    (void)state;
    s_starts++;
    return AKN_OK;
}

static akn_screen_t *screen(void *state)
{
    (void)state;
    return &s_screen;
}

static const akn_app_t k_free = {
    .id = "free", .title = "Free", .category = "T", .on_start = on_start, .screen = screen};
static const akn_app_t k_need = {.id = "need",
                                   .title = "Need",
                                   .category = "T",
                                   .on_start = on_start,
                                   .screen = screen,
                                   .caps_required = CAP_A | CAP_B};
static const akn_app_t *const k_apps[] = {&k_free, &k_need};

void setUp(void)
{}
void tearDown(void)
{}

static void test_gating(void)
{
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 2));
    TEST_ASSERT_TRUE(akn_app_available(&k_free));

    /* none */
    TEST_ASSERT_FALSE(akn_app_available(&k_need));
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, akn_app_launch("need"));
    TEST_ASSERT_TRUE(ui_port_log_contains("app: need needs caps 0x00000005"));
    TEST_ASSERT_EQUAL(0, s_starts);

    /* one of two */
    akn_app_set_caps(CAP_A);
    TEST_ASSERT_TRUE(ui_port_log_contains("app: caps 0x00000001"));
    TEST_ASSERT_FALSE(akn_app_available(&k_need));
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, akn_app_launch("need"));

    /* no requirement: unaffected */
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("free"));
    TEST_ASSERT_EQUAL(1, s_starts);
    akn_app_stop_current();
    akn_ui_tick();

    /* all, plus unknown bits */
    akn_app_set_caps(CAP_A | CAP_B | 0x80000000u);
    TEST_ASSERT_TRUE(akn_app_available(&k_need));
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("need"));
    TEST_ASSERT_EQUAL(2, s_starts);

    /* lost while running: the app stays until it leaves, then is refused */
    akn_app_set_caps(0);
    akn_ui_tick();
    TEST_ASSERT_EQUAL(AKN_ERR_BUSY, akn_app_launch("free"));
    akn_app_stop_current();
    akn_ui_tick();
    TEST_ASSERT_EQUAL(AKN_ERR_NOT_SUPPORTED, akn_app_launch("need"));
    TEST_ASSERT_EQUAL(2, s_starts);

    /* restored */
    akn_app_set_caps(CAP_A | CAP_B);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("need"));
    akn_app_stop_current();
    akn_ui_tick();
}

static void pin(const char *name, uint64_t want)
{
    akn_ui_tick();
    uint64_t h = ui_port_fb_hash();
    if (h != want) {
        char path[64];
        snprintf(path, sizeof path, "ui_caps_%s.ppm", name);
        (void)ui_port_dump_ppm(path);
        printf("caps %s hash 0x%016llx (see %s)\n", name, (unsigned long long)h, path);
    }
    TEST_ASSERT_EQUAL_HEX64(want, h);
}

/* After test_gating: the category list has one row "T (1)" (Need needs caps). */
static void test_launcher_rows(void)
{
    akn_app_set_caps(0);
    akn_ui_tick();
    pin("need_dimmed", UINT64_C(0xda5eb2ac0c219c97)); /* "T (1)" */
    ui_port_short(AKN_KEY_OK); /* open the T category */
    akn_ui_tick();
    ui_port_short(AKN_KEY_DOWN); /* Free 0 -> Need 1 (dimmed, skipped) */
    akn_ui_tick();
    ui_port_short(AKN_KEY_OK); /* launches Free */
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: start free"));
    akn_app_stop_current();
    akn_ui_tick();
    ui_port_short(AKN_KEY_BACK); /* back to the category list */
    akn_ui_tick();

    akn_app_set_caps(CAP_A | CAP_B); /* restored: selectable, count now 2 */
    akn_ui_tick();
    ui_port_short(AKN_KEY_OK); /* enter T: Free 0, Need 1 */
    akn_ui_tick();
    pin("need_enabled", UINT64_C(0x53a8fbb3af558087)); /* T list with Need enabled */
    ui_port_reset_records();
    ui_port_short(AKN_KEY_DOWN);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=1 \"Need\""));
    ui_port_reset_records();
    akn_app_set_caps(CAP_A); /* dimmed under the selection: it moves, silently */
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=0 \"Free\""));
    pin("selection_moved", UINT64_C(0x15dee0022867e554)); /* T list, Free selected */
    ui_port_short(AKN_KEY_OK);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: start free"));
    akn_app_stop_current();
    akn_ui_tick();
    ui_port_short(AKN_KEY_BACK); /* back to the category list */
    akn_ui_tick();
}

/* After test_launcher_rows: category list open, selection on T row 0, caps CAP_A. */
static void test_selection_behind_an_open_app(void)
{
    akn_app_set_caps(CAP_A | CAP_B);
    akn_ui_tick();
    ui_port_short(AKN_KEY_OK); /* enter T */
    akn_ui_tick();
    ui_port_short(AKN_KEY_DOWN); /* Need */
    akn_ui_tick();
    ui_port_short(AKN_KEY_OK);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: start need"));

    /* lost and back while the app is open: the selection stays on its row */
    ui_port_reset_records();
    akn_app_set_caps(CAP_A);
    akn_ui_tick();
    TEST_ASSERT_FALSE(ui_port_log_contains("menu: sel="));
    akn_app_set_caps(CAP_A | CAP_B);
    akn_app_stop_current();
    akn_ui_tick();
    TEST_ASSERT_FALSE(ui_port_log_contains("menu: sel="));
    ui_port_short(AKN_KEY_OK);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("app: start need"));

    /* still lost when the app leaves: only then does it move */
    ui_port_reset_records();
    akn_app_set_caps(CAP_A);
    akn_ui_tick();
    TEST_ASSERT_FALSE(ui_port_log_contains("menu: sel="));
    akn_app_stop_current();
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=0 \"Free\""));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_gating);
    RUN_TEST(test_launcher_rows);
    RUN_TEST(test_selection_behind_an_open_app);
    return UNITY_END();
}
