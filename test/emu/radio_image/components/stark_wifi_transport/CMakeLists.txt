# Test substitute for components/stark_wifi_transport (STARK-1007, ADR-0032): the
# same receive-only API, answered by a canned 802.11 beacon instead of esp_wifi,
# so the service and app are exercised in the emulator with no RF. Test image
# only. Steered by the GDB poke emu_wifi_scene (scripts/test_emu.py POKE_VARS).
idf_component_register(
    SRCS
        "wifi_transport_fake.c"
    INCLUDE_DIRS
        "../../../../../components/stark_wifi_transport/include"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        freertos
)
