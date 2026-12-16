# dot11_mgmt.c: pure management-frame builder (AKN-0001) — host-tested.
# wifi_attack_port.c: the esp_wifi port (transmit + monitor mode) — target-only.
idf_component_register(
    SRCS
        "dot11_mgmt.c"
        "port/wifi_attack_port.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        stark_board
    PRIV_REQUIRES
        esp_wifi
)
