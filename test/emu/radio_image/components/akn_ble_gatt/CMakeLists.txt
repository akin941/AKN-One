# Test substitute for components/akn_ble_gatt (AKN-0012, ADR-0062): the pure
# GATT core from the production component plus the fake client port (no
# NimBLE or BT controller), so the radio test image compiles the GATT client
# path with a fake seam. Test image only; nothing starts at boot.
idf_component_register(
    SRCS
        "ble_gatt_port_fake.c"
        "../../../../../components/akn_ble_gatt/gatt_core.c"
    INCLUDE_DIRS
        "../../../../../components/akn_ble_gatt/include"
    REQUIRES
        akn_err
)
