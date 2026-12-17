# Sub-GHz (AKN-0601…0605, ADR-0022). The register profiles, the CC1101 driver
# and the module service are pure and host-tested; akn_subghz.c binds them to
# the claimed slot, akn_subghz_transport and FreeRTOS (target-only). L3.
idf_component_register(
    SRCS
        "cc1101_regs.c"
        "cc1101_drv.c"
        "subghz_rssi.c"
        "subghz_raw.c"
        "subghz_decode.c"
        "subghz_txpolicy.c"
        "subghz_svc.c"
        "akn_subghz.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_subghz_transport
    PRIV_REQUIRES
        akn_event
        akn_log
        akn_module
        esp_timer
        freertos
)
