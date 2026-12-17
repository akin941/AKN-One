# Test substitute for components/akn_ble_transport (AKN-1007, ADR-0032/0029):
# the same receive-only API, answered by a canned advertising report instead of
# NimBLE, so the analysis app's pump runs in the emulator with no BT. Test image
# only. Steered by the GDB poke emu_ble_scene (scripts/test_emu.py POKE_VARS).
idf_component_register(
    SRCS
        "ble_transport_fake.c"
    INCLUDE_DIRS
        "../../../../../components/akn_ble_transport/include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        freertos
)
