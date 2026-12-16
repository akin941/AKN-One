# BLE analysis (STARK-1002…1006, ADR-0027/0029). The advertising-PDU dissector
# (ble_adv.c) and the analysis step (ble_svc.c) are pure, host-tested cores;
# stark_ble.c binds them to the NimBLE observer transport and FreeRTOS and runs
# the service task (target-only). L3 — the pure cores stay host-testable.
idf_component_register(
    SRCS
        "ble_adv.c"
        "ble_svc.c"
        "stark_ble.c"
    INCLUDE_DIRS
        "include"
    LDFRAGMENTS
        "linker.lf"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        stark_event
        stark_log
        stark_ble_transport
        freertos
)
