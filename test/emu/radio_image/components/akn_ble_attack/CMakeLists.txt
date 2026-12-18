# Test substitute for components/akn_ble_attack (AKN-0010, ADR-0032/ADR-0053):
# the same advertising-port API, answered without NimBLE or a BT controller, so
# the radio test image compiles the BLE TX port with a fake seam. Test image
# only; no firmware path calls it at boot.
idf_component_register(
    SRCS
        "ble_attack_port_fake.c"
        "../../../../../components/akn_ble_attack/adv_build.c"
        "../../../../../components/akn_ble_attack/adv_policy.c"
        "../../../../../components/akn_ble_attack/ble_spam_ctrl.c"
        "../../../../../components/akn_ble_attack/conn_flood_ctrl.c"
    INCLUDE_DIRS
        "../../../../../components/akn_ble_attack/include"
    REQUIRES
        akn_err
)
