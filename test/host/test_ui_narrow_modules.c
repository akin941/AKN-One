/*
 * test_ui_narrow_modules.c — the Modules inspector on a 240x240 panel (TASKS.md AKN-1602), on
 * the fakes of test_ui_modules.c: the list, a long module name, and a slot's details with the
 * Declared row in its short wording.
 */
#include <stdio.h>
#include <string.h>
#include "modulesapp.h"
#include "akn_app.h"
#include "akn_display.h"
#include "akn_event.h"
#include "akn_input.h"
#include "akn_theme.h"
#include "akn_ui.h"
#include "ui_port.h"
#include "ui_port_module.h"
#include "ui_port_narrow.h"
#include "unity.h"

extern const akn_app_t app_modules;
static const akn_app_t *const k_apps[] = {&app_modules};

#define X AKN_THEME_TEXT_X

void setUp(void)
{}
void tearDown(void)
{}

static void press(akn_key_t k)
{
    ui_port_short(k);
    akn_ui_tick();
}

static void notify(void)
{
    akn_event_t e = {.type = AKN_EVT_SYSTEM};
    e.system.id = AKN_SYS_MODULE;
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_publish(&e));
    akn_ui_tick();
}

static akn_module_entry_t slot(uint8_t n, akn_module_state_t st, const char *name,
                                 uint32_t declared, uint32_t confirmed)
{
    akn_module_entry_t e;
    memset(&e, 0, sizeof e);
    e.kind = AKN_MODULE_SLOT;
    e.state = st;
    e.slot = n;
    e.id = 0x0101;
    e.rev = 2;
    e.declared = declared;
    e.confirmed = confirmed;
    (void)snprintf(e.name, sizeof e.name, "%s", name);
    return e;
}

static akn_module_entry_t provider(akn_module_kind_t kind, const char *name, uint32_t caps,
                                     bool on)
{
    akn_module_entry_t e;
    memset(&e, 0, sizeof e);
    e.kind = kind;
    e.state = on ? AKN_MODULE_KNOWN : AKN_MODULE_ABSENT;
    e.declared = caps;
    e.confirmed = on ? caps : 0;
    (void)snprintf(e.name, sizeof e.name, "%s", name);
    return e;
}

static void set_table(akn_module_entry_t s0, bool nfc)
{
    akn_module_entry_t list[4] = {
        s0, slot(1, AKN_MODULE_ABSENT, "", 0, 0),
        provider(AKN_MODULE_ONBOARD, "IR", AKN_CAP_IR_TX | AKN_CAP_IR_RX, true),
        provider(AKN_MODULE_BUS, "NFC reader", AKN_CAP_NFC, nfc)};
    ui_port_module_set(list, 4);
}

static void test_the_list_and_a_slots_details(void)
{
    ui_port_narrow_begin();
    TEST_ASSERT_EQUAL(AKN_OK, akn_event_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_display_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_ui_init());
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_init(k_apps, 1));
    set_table(slot(0, AKN_MODULE_ABSENT, "", 0, 0), false);
    TEST_ASSERT_EQUAL(AKN_OK, akn_app_launch("modules"));
    akn_ui_tick();
    ui_port_narrow_assert_inside("empty", true);
    ui_port_narrow_assert_row("empty", 0, X, "IR", "Fitted", true, false);
    ui_port_narrow_assert_row("empty", 3, X, "Slot 1", "No ID", false, false);

    press(AKN_KEY_DOWN);
    press(AKN_KEY_DOWN); /* Slot 0 */
    set_table(slot(0, AKN_MODULE_KNOWN, "ABCDEFGHIJKLMNOPQR", AKN_CAP_NFC | 0x80000000u,
                   AKN_CAP_NFC),
              true);
    notify();
    ui_port_narrow_assert_inside("known_long_name", true);
    ui_port_narrow_assert_row("known_long_name", 1, X, "NFC reader", "Present", false, false);
    ui_port_narrow_assert_row("known_long_name", 2, X, "Slot 0", "ABCDEFGHIJKLMNOPQR", true, false);
    press(AKN_KEY_OK);
    akn_ui_tick();
    TEST_ASSERT_TRUE(ui_port_log_contains("modules: detail Declared: not proof of ID"));
    ui_port_narrow_assert_inside("detail_known", true);
    ui_port_narrow_assert_row_in("detail_known", 2, X, "ID", "0x0101 rev 2", AKN_THEME_DISABLED,
                                 AKN_THEME_BG, false);
    ui_port_narrow_assert_row_in("detail_known", 4, X, "Unknown", "0x80000000",
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
    /* "Declared" and "not proof of identity" are 30 cells */
    ui_port_narrow_assert_row_in("detail_known", 5, X, "Declared", "not proof of ID",
                                 AKN_THEME_DISABLED, AKN_THEME_BG, false);
}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_the_list_and_a_slots_details);
    return UNITY_END();
}
