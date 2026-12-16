/*
 * test_board.c — host unit tests for stark_board_validate()
 * Compiles against stark_board.c only (the pure, board-agnostic half of
 * stark_board) — board_devkitc1.c is ESP-IDF-dependent and not linked here.
 */
#include "stark_board.h"
#include "unity.h"

/* Mirrors HARDWARE.md §2's normative DevKitC-1 map — a genuinely valid map. */
static stark_board_pins_t good_map(void)
{
    stark_board_pins_t p = {
        .sclk = 12,
        .mosi = 11,
        .miso = 13,
        .tft_cs = 10,
        .tft_dc = 9,
        .tft_rst = 14,
        .tft_bl = 21,
        .tft_sclk = -1,
        .tft_mosi = -1,
        .nfc_spi_cs = -1,
        .nfc_spi_rst = -1,
        .key = {4, 5, 6, 7, 15, 16},
        .buzzer = 17,
        .led_status = 18,
        .sd_cs = 8,
        .i2c_sda = 1,
        .i2c_scl = 2,
        .ir_tx = 47,
        .ir_rx = 48,
        .lab_uart_tx = 38,
        .lab_uart_rx = 39,
        .tft_spi_hz = 20000000,
        .module = {{.cs = 40, .irq0 = 41, .irq1 = 42, .en = -1, .eeprom_addr = 0x50},
                   {.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1, .eeprom_addr = 0x51}},
    };
    return p;
}

void test_stark_board_validate_accepts_good_map(void)
{
    stark_board_pins_t p = good_map();
    TEST_ASSERT_EQUAL(STARK_OK, stark_board_validate(&p));
}

/* STARK-0503: module lines join the map's collision and reserved checks. */
void test_stark_board_validate_checks_module_slots(void)
{
    stark_board_pins_t p = good_map();
    p.module[1].cs = p.module[0].cs; /* crossed chip selects */
    TEST_ASSERT_NOT_EQUAL(STARK_OK, stark_board_validate(&p));
    p = good_map();
    p.module[0].irq0 = p.tft_cs; /* a collision with the panel */
    TEST_ASSERT_NOT_EQUAL(STARK_OK, stark_board_validate(&p));
    p = good_map();
    p.module[1].en = 30; /* reserved: flash/PSRAM */
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_SUPPORTED, stark_board_validate(&p));
    p = good_map();
    p.module[1].cs = 3; /* a second wired slot is legal when the pin is free */
    TEST_ASSERT_EQUAL(STARK_OK, stark_board_validate(&p));
}

void test_stark_board_validate_rejects_colliding_map(void)
{
    stark_board_pins_t p = good_map();
    p.buzzer = p.led_status; /* two fields, same GPIO */
    TEST_ASSERT_NOT_EQUAL(STARK_OK, stark_board_validate(&p));
}

void test_stark_board_validate_rejects_reserved_pin(void)
{
    stark_board_pins_t p = good_map();
    p.tft_bl = 30; /* inside 26-37, internal flash/PSRAM */
    TEST_ASSERT_NOT_EQUAL(STARK_OK, stark_board_validate(&p));
}

void test_stark_board_validate_checks_ir_pins(void)
{
    stark_board_pins_t p = good_map();
    p.ir_rx = p.buzzer; /* STARK-0303: IR pins join the collision check */
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, stark_board_validate(&p));
    p = good_map();
    p.ir_tx = -1;
    p.ir_rx = -1; /* a board without IR */
    TEST_ASSERT_EQUAL(STARK_OK, stark_board_validate(&p));
}

/* Mirrors HARDWARE.md §2.5's breadboard kit map (ADR-0045). */
static stark_board_pins_t kit_map(void)
{
    stark_board_pins_t p = good_map();
    p.tft_cs = -1;
    p.tft_sclk = 10;
    p.tft_mosi = 3;
    p.nfc_spi_cs = 40;
    p.nfc_spi_rst = 41;
    p.module[0] = (stark_board_module_slot_t){.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1};
    p.module[1] = (stark_board_module_slot_t){.cs = -1, .irq0 = -1, .irq1 = -1, .en = -1};
    return p;
}

void test_stark_board_validate_accepts_kit_map(void)
{
    stark_board_pins_t p = kit_map();
    TEST_ASSERT_EQUAL(STARK_OK, stark_board_validate(&p));
}

/* ADR-0045: the panel's own bus and the RC522 lines join the collision and range checks. */
void test_stark_board_validate_checks_kit_pins(void)
{
    stark_board_pins_t p = kit_map();
    p.tft_sclk = p.sclk; /* the panel's bus on SPI2's clock */
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, stark_board_validate(&p));
    p = kit_map();
    p.nfc_spi_cs = p.sd_cs; /* RC522 and card on one chip select */
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, stark_board_validate(&p));
    p = kit_map();
    p.nfc_spi_rst = p.tft_mosi;
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, stark_board_validate(&p));
    p = kit_map();
    p.tft_mosi = 33; /* reserved: flash/PSRAM */
    TEST_ASSERT_EQUAL(STARK_ERR_NOT_SUPPORTED, stark_board_validate(&p));
    p = kit_map();
    p.nfc_spi_cs = -1;
    p.nfc_spi_rst = -1; /* a kit without the RC522 */
    TEST_ASSERT_EQUAL(STARK_OK, stark_board_validate(&p));
}

/* Half a panel bus, or a CS-less panel on the shared bus, is a wiring mistake. */
void test_stark_board_validate_checks_panel_bus(void)
{
    stark_board_pins_t p = kit_map();
    p.tft_mosi = -1; /* a clock without data */
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, stark_board_validate(&p));
    p = kit_map();
    p.tft_sclk = -1; /* data without a clock */
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, stark_board_validate(&p));
    p = good_map();
    p.tft_cs = -1; /* no CS on the shared SPI2: the card's traffic would reach the panel */
    TEST_ASSERT_EQUAL(STARK_ERR_INVALID_ARG, stark_board_validate(&p));
    p = kit_map();
    p.tft_cs = 42; /* a panel with CS may still have its own bus */
    TEST_ASSERT_EQUAL(STARK_OK, stark_board_validate(&p));
}

void test_stark_board_validate_rejects_null(void)
{
    TEST_ASSERT_NOT_EQUAL(STARK_OK, stark_board_validate(NULL));
}

/* Unity requires setUp and tearDown functions */
void setUp(void)
{}

void tearDown(void)
{}

int main(void)
{
    UNITY_BEGIN();
    RUN_TEST(test_stark_board_validate_accepts_good_map);
    RUN_TEST(test_stark_board_validate_rejects_colliding_map);
    RUN_TEST(test_stark_board_validate_checks_module_slots);
    RUN_TEST(test_stark_board_validate_rejects_reserved_pin);
    RUN_TEST(test_stark_board_validate_checks_ir_pins);
    RUN_TEST(test_stark_board_validate_accepts_kit_map);
    RUN_TEST(test_stark_board_validate_checks_kit_pins);
    RUN_TEST(test_stark_board_validate_checks_panel_bus);
    RUN_TEST(test_stark_board_validate_rejects_null);
    return UNITY_END();
}
