# BLE GATT explorer (TASKS.md AKN-0012, ADR-0062): gatt_core.c is the pure,
# host-tested UUID/property/model/state-machine core (no ESP-IDF headers);
# port/ble_gatt_port.c is the NimBLE GATT client port, the only radio caller
# in this component (lazy host, no boot start). L3 — core is host-testable,
# port stays thin.
idf_component_register(
    SRCS
        "gatt_core.c"
        "port/ble_gatt_port.c"
    INCLUDE_DIRS
        "include"
    LDFRAGMENTS
        "linker.lf"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        bt
        freertos
)
