/*
 * test_ui_narrow_storage.c — the Storage app on a 240x240 panel (TASKS.md AKN-1602), on the
 * fakes of test_ui_storage.c: a small card's status as on 320x240, a 32 GB card's figures
 * without the "Mounted, " that no longer fits, and the eject dialog.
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
#include "ui_port.h"
#include "ui_port_narrow.h"
#include "ui_port_storage.h"
#include "unity.h"

extern const akn_app_t app_storage;
static const akn_app_t *const k_apps[] = {&app_storage};

#define X AKN_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

static void frame(void)
{
    akn_ui_tick();
}

static void test_the_status_row_keeps_the_figures(void)
{
    hal_host_set_now_us(0);
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    TEST_ASSERT_EQUAL(AKN_OK, storage_ui_init());
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    frame();
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("storage"));
    frame();
    ui_port_narrow_assert_inside("mounted_64", true);
    ui_port_narrow_assert_row_in("mounted_64", 0, X, "Mounted, 48 of 64 MB free", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    ui_port_narrow_assert_row("mounted_64", 1, X, "Eject", NULL, true, false);
    ui_port_narrow_assert_row("mounted_64", 3, X, "Write test (100 kB)", NULL, false, false);

    ui_port_storage_set(AKN_STORAGE_MOUNTED, 32768ull << 20, 31744ull << 20);
    frame();
    ui_port_narrow_assert_inside("mounted_32g", true);
    ui_port_narrow_assert_row_in("mounted_32g", 0, X, "31744 of 32768 MB free", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);

    ui_port_reset_records();
    ui_port_short(AKN_KEY_OK); /* Eject */
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("dialog: open \"Eject card?\""));
    ui_port_narrow_assert_inside("eject_confirm", true);
    ui_port_short(AKN_KEY_BACK);
    frame();

    /* File manager screens on the narrow panel (AKN-0018). */
    ui_port_worker_inline(true);
    ui_port_storage_clear_files();
    ui_port_storage_add_file_in(AKN_DIR_CAPTURES, "A.txt", "one\ntwo\n");
    ui_port_storage_add_file_in(AKN_DIR_CAPTURES, "bin.dat", "a\x01" "b");
    ui_port_storage_set(AKN_STORAGE_MOUNTED, 64ull << 20, 48ull << 20);
    frame();
    ui_port_reset_records();
    for (int i = 0; i < 4; i++) {
        ui_port_short(AKN_KEY_DOWN);
        frame();
    }
    ui_port_short(AKN_KEY_OK); /* Browse files */
    frame();
    ui_port_narrow_assert_inside("files_dirs", true);
    ui_port_narrow_assert_row_in("files_dirs", 0, X, "48.0/64.0 MB free", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    ui_port_narrow_assert_row("files_dirs", 1, X, "captures", NULL, true, false);
    ui_port_narrow_assert_row("files_dirs", 2, X, "logs", NULL, false, false);

    ui_port_short(AKN_KEY_OK); /* captures */
    frame();
    frame();
    ui_port_narrow_assert_inside("files_list", true);
    ui_port_narrow_assert_row_in("files_list", 0, X, "captures: 2 files", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    ui_port_narrow_assert_row("files_list", 1, X, "A.txt", "8 B", true, false);
    ui_port_narrow_assert_row("files_list", 2, X, "bin.dat", "3 B", false, false);

    ui_port_short(AKN_KEY_OK); /* file actions */
    frame();
    ui_port_narrow_assert_inside("file_actions", true);
    ui_port_narrow_assert_row_in("file_actions", 0, X, "A.txt", "8 B", AKN_THEME_DISABLED,
                                 AKN_THEME_BG, false);
    ui_port_narrow_assert_row("file_actions", 1, X, "View text", NULL, true, false);
    ui_port_narrow_assert_row("file_actions", 2, X, "Rename...", NULL, false, false);
    ui_port_narrow_assert_row("file_actions", 3, X, "Delete", NULL, false, false);

    ui_port_short(AKN_KEY_OK); /* view text */
    frame();
    frame();
    ui_port_narrow_assert_inside("text_view", true);
    ui_port_narrow_assert_text("text_view", &gfx_font_mono10, X, (int16_t)(16 + 4), "one",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("text_view", &gfx_font_mono10, X, (int16_t)(16 + 4 + 12), "two",
                               AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("text_view", &gfx_font_mono10, X, (int16_t)(16 + 224 - 12),
                               "lines 1-2/2", AKN_THEME_DISABLED, AKN_THEME_BG);
    ui_port_short(AKN_KEY_BACK); /* text -> actions */
    frame();
    ui_port_short(AKN_KEY_DOWN);
    frame();
    ui_port_short(AKN_KEY_DOWN);
    frame();
    TEST_ASSERT_TRUE(ui_port_log_contains("menu: sel=3 \"Delete\""));
    ui_port_short(AKN_KEY_OK);
    frame();
    ui_port_narrow_assert_dialog("delete_confirm", "Delete file?",
                                 "Delete captures/A.txt?\nThis cannot be undone.",
                                 "OK: confirm  BACK: cancel");
    ui_port_short(AKN_KEY_BACK);
    frame();
    ui_port_short(AKN_KEY_BACK); /* actions -> list */
    frame();
    ui_port_short(AKN_KEY_DOWN); /* bin.dat */
    frame();
    ui_port_short(AKN_KEY_OK);
    frame();
    ui_port_short(AKN_KEY_OK); /* view text */
    frame();
    frame();
    ui_port_narrow_assert_inside("binary_view", true);
    ui_port_narrow_assert_text("binary_view", &gfx_font_mono10, X, (int16_t)(16 + 4),
                               "binary file", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_narrow_assert_text("binary_view", &gfx_font_mono10, X, (int16_t)(16 + 4 + 12),
                               "size 3 B", AKN_THEME_FG, AKN_THEME_BG);
    ui_port_short(AKN_KEY_BACK);
    frame();
    ui_port_short(AKN_KEY_BACK); /* list */
    frame();
    ui_port_storage_set(AKN_STORAGE_EXPORTED, 64ull << 20, 48ull << 20);
    frame();
    ui_port_narrow_assert_inside("files_exported", true);
    ui_port_narrow_assert_row_in("files_exported", 0, X, "storage exported over USB", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    ui_port_storage_set(AKN_STORAGE_ABSENT, 0, 0);
    frame();
    ui_port_narrow_assert_inside("files_absent", true);
    ui_port_narrow_assert_row_in("files_absent", 0, X, "storage unavailable", NULL,
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    ui_port_worker_inline(false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_status_row_keeps_the_figures);
    return UNITY_END();
}
