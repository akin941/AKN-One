# Module bus (AKN-0501…0505, ADR-0021). The descriptor parser and discovery
# core are pure and host-tested; akn_module.c binds them to the transport and
# FreeRTOS (target-only). L3.
idf_component_register(
    SRCS
        "module_desc.c"
        "module_core.c"
        "akn_module.c"
        "akn_module_spi.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_event
        akn_board
        akn_log
        esp_driver_spi
        akn_module_transport
        freertos
)
