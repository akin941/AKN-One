# Web: UI (TASKS.md AKN-0037, ADR-0085): lab warning, WPA2-PSK softAP + HTTP
# server ownership on the Network row (after DNS/DHCP, before Node: Link),
# running screen with SSID/password/address/clients/last request and BACK
# stop. Pure HTTP/server cores and the softAP + lwIP socket port live in
# akn_webui; webui_tick.c is the target-only 500 ms refresh source.
idf_component_register(SRCS "app_webui.c" "webui_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_log
             akn_wifi akn_webui esp_timer
    WHOLE_ARCHIVE)
