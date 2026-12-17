# akn_event_core.c: the pure core (AKN-0009) — host-tested, no OS.
# akn_event.c: the global bus, its FreeRTOS port (AKN-0010) — target-only.
idf_component_register(
    SRCS
        "akn_event_core.c"
        "akn_event.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_hal
        freertos
)
