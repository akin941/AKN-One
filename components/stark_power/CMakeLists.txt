# Power management, part 1 (STARK-1301/1302, ADR-0038): the backlight's idle policy (power_idle.c),
# pure and host-tested, and the service that binds it to the clock and the backlight
# (stark_power.c). L3: the pure core stays host-testable.
idf_component_register(
    SRCS
        "power_idle.c"
        "stark_power.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        stark_err
        stark_event
    PRIV_REQUIRES
        stark_display
        stark_hal
        stark_input
        stark_log
        stark_settings
)
