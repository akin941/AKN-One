# One pin table per board variant (Kconfig STARK_BOARD), one shared
# stark_board_init() (board_init.c). GPIO numbers live only in the pin tables.
if(CONFIG_STARK_BOARD_DEVKITC1_KIT)
    set(stark_board_pin_table "board_devkitc1_kit.c")
else()
    set(stark_board_pin_table "board_devkitc1.c")
endif()

idf_component_register(
    SRCS
        "stark_board.c"
        "board_init.c"
        "${stark_board_pin_table}"
        "stark_led.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        stark_err
        esp_driver_gpio
        esp_driver_i2c
        esp_driver_spi
        esp_timer
)
