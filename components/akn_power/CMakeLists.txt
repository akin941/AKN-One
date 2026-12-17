# Power management, part 1 (AKN-1301/1302, ADR-0038): the backlight's idle policy (power_idle.c),
# pure and host-tested, and the service that binds it to the clock and the backlight
# (akn_power.c). L3: the pure core stays host-testable.
idf_component_register(
    SRCS
        "power_idle.c"
        "akn_power.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_event
    PRIV_REQUIRES
        akn_display
        akn_hal
        akn_input
        akn_log
        akn_settings
)
