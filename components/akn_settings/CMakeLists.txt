# Typed settings over NVS (AKN-0204): settings_core.c is pure and
# host-tested; akn_settings.c is the NVS port (target-only). L3.
idf_component_register(
    SRCS
        "settings_core.c"
        "akn_settings.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_event
        akn_log
        nvs_flash
)
