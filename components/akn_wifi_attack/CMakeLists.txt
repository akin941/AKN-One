# dot11_mgmt.c: pure management-frame builder (AKN-0001) — host-tested.
# deauth_ctrl.c: pure deauth/disassoc controller (AKN-0006, ADR-0057) — host-tested.
# flood_ctrl.c: pure beacon/probe flood controller (AKN-0007, ADR-0058) — host-tested.
# port/wifi_attack_port.c: the esp_wifi port (transmit + channel + monitor) — target-only.
idf_component_register(
    SRCS
        "dot11_mgmt.c"
        "deauth_ctrl.c"
        "flood_ctrl.c"
        "port/wifi_attack_port.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_board
    PRIV_REQUIRES
        esp_wifi
        esp_event
)
