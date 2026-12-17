/*
 * test_ui_storage.c — storage on the host UI test port (TASKS.md
 * AKN-0202): the status-bar glyph for every state (pixels against the
 * glyph's own bitmap; NONE leaves the V0.1 bar untouched and only the glyph
 * rectangle repaints on a change), the composition root's bridge
 * (main/storage_ui.c: state -> glyph, the "SD card removed" alert only on
 * an unexpected loss) and the real Storage app (status text, eject confirm,
 * mount request) against a settable akn_storage.
 */
#include <stdio.h>
#include <string.h>
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_hal_host_control.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "storage_ui.h"
#include "storage_wtest.h"
#include "ui_port.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_storage;
static const akn_app_t *const k_apps[] = {&app_storage};

/* The glyph's rectangle (ui_statusbar.c): 8 x 10 at the bar's right end. */
#define GX (UI_PORT_W - AKN_THEME_TITLE_X - 8)
#define GY ((AKN_THEME_STATUSBAR_H - 10) / 2)

static const uint8_t k_filled[10] = {0x3F, 0x7F, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static const uint8_t k_outline[10] = {0x3F, 0x41, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0x81, 0xFF};

void setUp(void)
{}
void tearDown(void)
{}

static void frame(void)
{
    akn_ui_tick();
}

static void set_state(akn_storage_state_t st)
{
    ui_port_reset_records();
    ui_port_storage_set(st, 64ull << 20, 48ull << 20);
    frame();
}

/* Every pixel of the glyph rectangle: set bits in `fg`, the rest bar colour. */
static void assert_glyph(const uint8_t *bits, uint16_t fg)
{
    for (int y = 0; y < 10; y++) {
        for (int x = 0; x < 8; x++) {
            bool on = bits != NULL && (bits[y] & (0x80u >> x)) != 0;
            uint16_t want = on ? fg : AKN_THEME_STATUS_BG;
            if (ui_port_pixel(GX + x, GY + y) != want) {
                char msg[64];
                snprintf(msg, sizeof msg, "glyph pixel %d,%d", x, y);
                TEST_FAIL_MESSAGE(msg);
            }
        }
    }
}

static void test_status_glyph_and_bridge(void)
{
    hal_host_set_now_us(0);
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    TEST_ASSERT_EQUAL(AKN_OK, storage_ui_init());
    frame();
    assert_glyph(NULL, 0); /* no card slot reported yet: the V0.1 bar */
    uint64_t v01_bar = ui_port_fb_hash();

    set_state(AKN_STORAGE_NOT_FITTED);
    TEST_ASSERT_EQUAL_UINT64(v01_bar, ui_port_fb_hash());
    TEST_ASSERT_EQUAL(0, ui_port_render_count()); /* nothing changed: nothing drawn */

    set_state(AKN_STORAGE_ABSENT);
    assert_glyph(k_outline, AKN_THEME_STATUS_DIM);
    TEST_ASSERT_EQUAL(1, ui_port_render_count()); /* just the glyph */
    gfx_rect_t a = ui_port_render_area(0);
    TEST_ASSERT_EQUAL(GX, a.x);
    TEST_ASSERT_EQUAL(GY, a.y);
    TEST_ASSERT_EQUAL(8, a.w);
    TEST_ASSERT_EQUAL(10, a.h);

    set_state(AKN_STORAGE_MOUNTED);
    assert_glyph(k_filled, AKN_THEME_STATUS_FG);
    set_state(AKN_STORAGE_EJECTED);
    assert_glyph(k_outline, AKN_THEME_STATUS_FG);
    TEST_ASSERT_FALSE(ui_port_log_contains("dialog: open")); /* eject is not a loss */
    set_state(AKN_STORAGE_UNUSABLE);
    assert_glyph(k_filled, AKN_THEME_ERROR);
    TEST_ASSERT_FALSE(ui_port_log_contains("dialog: open"));

    /* Only MOUNTED -> REMOVED raises the alert. */
    set_state(AKN_STORAGE_MOUNTED);
    set_state(AKN_STORAGE_REMOVED);
    assert_glyph(k_filled, AKN_THEME_ERROR);
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"SD card removed\""));
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: ok"));
    ui_port_reset_records();
    set_state(AKN_STORAGE_REMOVED); /* still removed: no second alert */
    TEST_ASSERT_FALSE(ui_port_log_contains("dialog: open"));
}

static void test_storage_app(void)
{
    set_state(AKN_STORAGE_MOUNTED);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("storage"));
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: status mounted"));
    TEST_ASSERT_TRUE(ui_port_log_contains("app: start storage"));

    /* The first enabled row is Eject (the status row is not selectable). */
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Eject card?\""));
    ui_port_short(AKN_KEY_BACK); /* cancel: nothing requested */
    frame();
    TEST_ASSERT_EQUAL(0, ui_port_storage_ejects());
    ui_port_short(AKN_KEY_OK);
    frame();
    ui_port_short(AKN_KEY_OK); /* confirm */
    frame();
    TEST_ASSERT_EQUAL(1, ui_port_storage_ejects());
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: eject requested"));

    /* The storage task's answer updates the status row. */
    ui_port_reset_records();
    ui_port_storage_set(AKN_STORAGE_EJECTED, 0, 0);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: status ejected"));
    TEST_ASSERT_TRUE(ui_port_render_count() > 0);

    /* Eject when not mounted asks nothing; Mount is always a request. */
    ui_port_reset_records();
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: eject: not mounted"));
    TEST_ASSERT_FALSE(ui_port_log_contains("dialog: open"));
    ui_port_short(AKN_KEY_DOWN);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=2 \"Mount\""));
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_EQUAL(1, ui_port_storage_mounts());

    /* Write test (AKN-0203): refused without a card; with one, the UI
     * port's worker stub declines, which the app reports. */
    ui_port_reset_records();
    ui_port_short(AKN_KEY_DOWN);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=3 \"Write test (100 kB)\""));
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: wtest refused: ejected"));
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    frame();
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: wtest not started: Not supported"));
    /* progress reaches the item's label */
    akn_event_t pe = {.type = AKN_EVT_APP_REQUEST};
    pe.app.id = AKN_APP_REQ_NOTIFY;
    pe.app.arg = 42;
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&pe));
    ui_port_reset_records();
    frame();
    TEST_ASSERT_TRUE(ui_port_render_count() > 0);
    ui_port_short(AKN_KEY_UP); /* back onto Mount for the pinned frame */
    frame();

    /* Every state has its status text. */
    static const akn_storage_state_t states[] = {AKN_STORAGE_ABSENT,     AKN_STORAGE_REMOVED,
                                                   AKN_STORAGE_UNUSABLE,   AKN_STORAGE_EJECTED,
                                                   AKN_STORAGE_NOT_FITTED, AKN_STORAGE_EXPORTED,
                                                   AKN_STORAGE_MOUNTED};
    for (size_t i = 0; i < sizeof states / sizeof states[0]; i++) {
        ui_port_reset_records();
        ui_port_storage_set(states[i], 64ull << 20, 48ull << 20);
        frame();
        char want[48];
        snprintf(want, sizeof want, "storageapp: status %s", akn_storage_state_str(states[i]));
        TEST_ASSERT_TRUE_MESSAGE(ui_port_log_contains(want), want);
    }
    /* The Storage app, mounted, Mount selected, write test at 42 %, USB export row
     * (inspected; regenerate the PPM by changing the hash, then look before pinning a new one). */
    uint64_t h = ui_port_fb_hash();
    if (h != UINT64_C(0x9792a77a207a0db8)) {
        (void)ui_port_dump_ppm("ui_storage_mounted.ppm");
        printf("storage frame hash 0x%016llx (see ui_storage_mounted.ppm)\n",
               (unsigned long long)h);
    }
    TEST_ASSERT_EQUAL_HEX64(UINT64_C(0x9792a77a207a0db8), h);
}

/* AKN-0003: the Storage app's USB export row: request, refusal notice, active
 * state and its Stop label, stop, and the stop on leaving the app. */
static void test_storage_app_usb_export(void)
{
    (void)akn_ui_pop_to_root(); /* the previous test leaves the Storage app open */
    set_state(AKN_STORAGE_MOUNTED);
    ui_port_storage_set_export_result(AKN_OK);
    int stops_before = ui_port_storage_export_stops();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("storage"));
    frame();
    /* Walk down to the fourth enabled row: USB export. */
    for (int i = 0; i < 3; i++) {
        ui_port_short(AKN_KEY_DOWN);
        frame();
    }
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=4 \"USB export\""));
    int exports_before = ui_port_storage_exports();
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_EQUAL(exports_before + 1, ui_port_storage_exports());
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: usb export requested"));

    /* Refusal: the storage task republishes the unchanged state with the
     * reason; the app says so instead of pretending it worked. */
    ui_port_reset_records();
    ui_port_storage_set_export_result(AKN_ERR_BUSY);
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: usb export refused: Busy"));
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"USB export refused\""));
    ui_port_short(AKN_KEY_OK);
    frame();
    /* The row is still selected: ask again, now that the storage task can. */
    ui_port_short(AKN_KEY_OK);
    frame();

    /* Granted: status says the PC owns the disk, the row becomes Stop. */
    ui_port_reset_records();
    ui_port_storage_set_export_result(AKN_OK);
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 64ull << 20, 48ull << 20);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: status exported"));
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: usb export active"));
    ui_port_short(AKN_KEY_UP);
    frame();
    ui_port_short(AKN_KEY_DOWN);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=4 \"Stop USB export\""));

    ui_port_reset_records();
    ui_port_short(AKN_KEY_OK);
    frame();
    TEST_ASSERT_EQUAL(stops_before + 1, ui_port_storage_export_stops());
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: usb export stop requested"));
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("storageapp: usb export stopped"));

    /* Leaving the app while exported also stops it. */
    ui_port_reset_records();
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 64ull << 20, 48ull << 20);
    frame();
    ui_port_short(AKN_KEY_BACK);
    frame();
    TEST_ASSERT_EQUAL(stops_before + 2, ui_port_storage_export_stops());
    TEST_ASSERT_TRUE(ui_port_log_contains("app: stop storage"));
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    frame();
}

static void test_wtest_crc32(void)
{
    /* The CRC-32/ISO-HDLC check value, and continuation across chunks. */
    const uint8_t *msg = (const uint8_t *)"123456789";
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u, storage_wtest_crc32(0, msg, 9));
    TEST_ASSERT_EQUAL_HEX32(0xCBF43926u,
                            storage_wtest_crc32(storage_wtest_crc32(0, msg, 4), msg + 4, 5));
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_status_glyph_and_bridge);
    RUN_TEST(test_storage_app);
    RUN_TEST(test_storage_app_usb_export);
    RUN_TEST(test_wtest_crc32);
    return UNITY_END();
}
