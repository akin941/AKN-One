# One pin table per board variant (Kconfig AKN_BOARD), one shared
# akn_board_init() (board_init.c). GPIO numbers live only in the pin tables.
if(CONFIG_AKN_BOARD_DEVKITC1_KIT)
    set(akn_board_pin_table "board_devkitc1_kit.c")
else()
    set(akn_board_pin_table "board_devkitc1.c")
endif()

idf_component_register(
    SRCS
        "akn_board.c"
        "board_init.c"
        "${akn_board_pin_table}"
        "akn_led.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_spi
        esp_timer
)
