# Wi-Fi Evil Twin + Captive Portal (TASKS.md AKN-0008, ADR-0059): SSID
# selection from the survey or manual entry, channel/security (open or
# WPA2-PSK)/portal template setup, explicit confirmation with the single-radio
# warning, running screen with clients/captures/portal address, BACK stop and
# safe AP/HTTP/DNS close on app exit. Pure portal/DNS/controller cores live in
# akn_wifi_attack; the AP/HTTP/DNS port is the only softAP caller.
idf_component_register(SRCS "app_wifi_evil_twin.c" "portal_store.c" "portal_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_wifi
             akn_wifi_attack akn_storage akn_diag akn_log
    LDFRAGMENTS "linker.lf"
    WHOLE_ARCHIVE)
