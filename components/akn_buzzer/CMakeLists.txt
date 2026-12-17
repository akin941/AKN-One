# AKN-0020: tone sequencer on LEDC channel 0 (via akn_hal) + UI feedback sounds.
idf_component_register(
    SRCS
        "buzzer.c"
        "buzzer_volume.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_board
        akn_hal
        esp_timer
        freertos
)
