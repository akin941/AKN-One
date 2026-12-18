# adv_build.c / adv_policy.c: pure builders and policy/arbiter (AKN-0010) —
# host-tested, no ESP-IDF headers. port/ble_attack_port.c: the NimBLE
# non-connectable advertising port — target-only, the only NimBLE caller in
# this component (ADR-0053).
idf_component_register(
    SRCS
        "adv_build.c"
        "adv_policy.c"
        "ble_spam_ctrl.c"
        "conn_flood_ctrl.c"
        "port/ble_attack_port.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        bt
        freertos
)
