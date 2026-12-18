# web_http_core.c / web_server_core.c: pure HTTP/1.1 parser, router,
# auth/CSRF/lockout, response builder and bounded connection loop
# (AKN-0037, ADR-0085) — host-tested, no ESP-IDF/lwIP headers.
# port/webui_port.c: the Web UI softAP + lwIP TCP port — target-only, the
# only esp_wifi/esp_netif/socket caller for this component.
idf_component_register(
    SRCS
        "web_http_core.c"
        "web_server_core.c"
        "port/webui_port.c"
        "port/webui_services.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_board
        akn_log
        akn_records
    PRIV_REQUIRES
        akn_storage
        akn_wifi
        akn_diag
        esp_wifi
        esp_event
        esp_netif
        esp_timer
        esp_app_format
        esp_hw_support
        heap
        freertos
        lwip
        nvs_flash
)
