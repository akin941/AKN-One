# input_core.c: the pure key state machine (AKN-0011) — host-tested.
# input_sample.c: key GPIO levels -> raw bitmap via akn_hal — host-tested.
# input_service.c: the esp_timer sampling service (AKN-0012) — target-only.
idf_component_register(
    SRCS
        "input_core.c"
        "input_sample.c"
        "input_service.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_board
    PRIV_REQUIRES
        akn_event
        akn_hal
        akn_log
        esp_timer
        freertos
)
