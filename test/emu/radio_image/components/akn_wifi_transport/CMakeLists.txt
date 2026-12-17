# Test substitute for components/akn_wifi_transport (AKN-1007, ADR-0032; AKN-0004):
# the same receive-only API, answered by canned 802.11 beacons instead of esp_wifi,
# so the service and app are exercised in the emulator with no RF. Test image
# only. Steered by the GDB poke emu_wifi_scene (scripts/test_emu.py POKE_VARS).
idf_component_register(
    SRCS
        "wifi_transport_fake.c"
    INCLUDE_DIRS
        "../../../../../components/akn_wifi_transport/include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        esp_timer
        freertos
)
