/*
 * test_ui_narrow_modules.c — the Modules inspector on a 240x240 panel (TASKS.md STARK-1602), on
 * the fakes of test_ui_modules.c: the list, a long module name, and a slot's details with the
 * Declared row in its short wording.
 */
#include <stdio.h>
#include <string.h>
#include "modulesapp.h"
#include "stark_app.h"
#include "stark_display.h"
#include "stark_event.h"
#include "stark_input.h"
#include "stark_theme.h"
#include "stark_ui.h"
#include "ui_port.h"
#include "ui_port_module.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const stark_app_t app_modules;
static const stark_app_t *const k_apps[] = {&app_modules};

#define X STARK_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

static void press(stark_key_t k)
{
    ui_port_short(k);
    stark_ui_tick();
}

static void notify(void)
{
    stark_event_t e = {.type = STARK_EVT_SYSTEM};
    e.system.id = STARK_SYS_MODULE;
    TEST_ASSERT_EQUAL(STARK_OK, stark_event_publish(&e));
    stark_ui_tick();
}

static stark_module_entry_t slot(uint8_t n, stark_module_state_t st, const char *name,
                                 uint32_t declared, uint32_t confirmed)
{
    stark_module_entry_t e;
    memset(&e, 0, sizeof e);
    e.kind = STARK_MODULE_SLOT;
    e.state = st;
    e.slot = n;
    e.id = 0x0101;
    e.rev = 2;
    e.declared = declared;
    e.confirmed = confirmed;
    (void)snprintf(e.name, sizeof e.name, "%s", name);
    return e;
}

static stark_module_entry_t provider(stark_module_kind_t kind, const char *name, uint32_t caps,
                                     bool on)
{
    stark_module_entry_t e;
    memset(&e, 0, sizeof e);
    e.kind = kind;
    e.state = on ? STARK_MODULE_KNOWN : STARK_MODULE_ABSENT;
    e.declared = caps;
    e.confirmed = on ? caps : 0;
    (void)snprintf(e.name, sizeof e.name, "%s", name);
    return e;
}

static void set_table(stark_module_entry_t s0, bool nfc)
{
    stark_module_entry_t list[4] = {
        s0, slot(1, STARK_MODULE_ABSENT, "", 0, 0),
        provider(STARK_MODULE_ONBOARD, "IR", STARK_CAP_IR_TX | STARK_CAP_IR_RX, true),
        provider(STARK_MODULE_BUS, "NFC reader", STARK_CAP_NFC, nfc)};
    ui_port_module_set(list, 4);
}

static void test_the_list_and_a_slots_details(void)
{
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(STARK_OK, stark_event_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_display_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_ui_init());
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_init(k_apps, 1));
    set_table(slot(0, STARK_MODULE_ABSENT, "", 0, 0), false);
    TEST_ASSERT_EQUAL(STARK_OK, stark_app_launch("modules"));
    stark_ui_tick();
    ui_port_narrow_assert_inside("empty", true);
    ui_port_narrow_assert_row("empty", 0, X, "IR", "Fitted", true, false);
    ui_port_narrow_assert_row("empty", 3, X, "Slot 1", "No ID", false, false);

    press(STARK_KEY_DOWN);
    press(STARK_KEY_DOWN); /* Slot 0 */
    set_table(slot(0, STARK_MODULE_KNOWN, "ABCDEFGHIJKLMNOPQR", STARK_CAP_NFC | 0x80000000u,
                   STARK_CAP_NFC),
              true);
    notify();
    ui_port_narrow_assert_inside("known_long_name", true);
    ui_port_narrow_assert_row("known_long_name", 1, X, "NFC reader", "Present", false, false);
    ui_port_narrow_assert_row("known_long_name", 2, X, "Slot 0", "ABCDEFGHIJKLMNOPQR", true, false);
    press(STARK_KEY_OK);
    stark_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("modules: detail Declared: not proof of ID"));
    ui_port_narrow_assert_inside("detail_known", true);
    ui_port_narrow_assert_row_in("detail_known", 2, X, "ID", "0x0101 rev 2", STARK_THEME_DISABLED,
                                 STARK_THEME_BG, false);
    ui_port_narrow_assert_row_in("detail_known", 4, X, "Unknown", "0x80000000",
                                 STARK_THEME_DISABLED, STARK_THEME_BG, false);
    /* "Declared" and "not proof of identity" are 30 cells */
    ui_port_narrow_assert_row_in("detail_known", 5, X, "Declared", "not proof of ID",
                                 STARK_THEME_DISABLED, STARK_THEME_BG, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_list_and_a_slots_details);
    return UNITY_END();
}
