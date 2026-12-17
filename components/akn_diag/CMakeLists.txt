# Diagnostics v1 (AKN-0109): diag_core.c is pure and host-tested;
# akn_diag.c is the esp_timer sampler (target-only). L3.
# The self-test (AKN-0707): selftest_core.c (the runner) and selftest_report.c (the report
# formatter) are pure and host-tested; akn_diag.c binds the runner to the clock, the log and
# the event bus.
idf_component_register(
    SRCS
        "diag_core.c"
        "selftest_core.c"
        "selftest_report.c"
        "selftest_svc.c"
        "akn_diag.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_event
        akn_hal
        akn_log
        esp_timer
        heap
        freertos
        akn_fwupdate
        spi_flash
        esp_app_format
)
