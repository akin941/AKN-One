# BLE transport (STARK-1006, ADR-0027/0029): the only NimBLE caller, a passive
# observer scan, receive-only. L1 hardware port. The emulator test image
# substitutes this component with a fake; the production image builds this file
# but the service opens it lazily, never at boot (ADR-0028).
idf_component_register(
    SRCS
        "ble_transport.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        bt
        freertos
)
