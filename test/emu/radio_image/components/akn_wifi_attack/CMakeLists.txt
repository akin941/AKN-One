# Test substitute for components/akn_wifi_attack (AKN-0034, ADR-0082): the
# production component's pure WPS cores (wps_core/wps_pin/wps_crypto/wps_dh/
# wps_air_core/wps_air_sm) and the existing attack/AP ports unchanged, with
# port/wps_air_port.c replaced by a fake WPS air port that walks scripted
# auth/assoc/EAPOL/M1-M8 stages and answers from emu_wps_scene (split success
# with fake PIN/PSK, single NACK, AP lockout, timeout, error, unavailable).
# Test image only; no 802.11 frame is on the air. Logs carry numbers/state only.
idf_component_register(
    SRCS
        "../../../../../components/akn_wifi_attack/dot11_mgmt.c"
        "../../../../../components/akn_wifi_attack/deauth_ctrl.c"
        "../../../../../components/akn_wifi_attack/flood_ctrl.c"
        "../../../../../components/akn_wifi_attack/portal_core.c"
        "../../../../../components/akn_wifi_attack/captive_dns_core.c"
        "../../../../../components/akn_wifi_attack/portal_ctrl.c"
        "../../../../../components/akn_wifi_attack/trigger_ctrl.c"
        "../../../../../components/akn_wifi_attack/wps_core.c"
        "../../../../../components/akn_wifi_attack/wps_pin.c"
        "../../../../../components/akn_wifi_attack/wps_crypto.c"
        "../../../../../components/akn_wifi_attack/wps_dh.c"
        "../../../../../components/akn_wifi_attack/wps_air_core.c"
        "../../../../../components/akn_wifi_attack/wps_air_sm.c"
        "../../../../../components/akn_wifi_attack/port/wifi_attack_port.c"
        "../../../../../components/akn_wifi_attack/port/wifi_ap_port.c"
        "wps_air_port_fake.c"
    INCLUDE_DIRS
        "../../../../../components/akn_wifi_attack/include"
    REQUIRES
        akn_board
    PRIV_REQUIRES
        esp_wifi
        esp_event
        esp_netif
        esp_http_server
        esp_timer
        lwip
        freertos
)
