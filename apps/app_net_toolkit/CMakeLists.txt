# Network Toolkit core STA app (TASKS.md AKN-0016, ADR-0065): SSID/password
# entry, confirmed STA connect with state/error/IP, ping sweep, ARP table,
# bounded TCP port scan, A/AAAA/PTR DNS lookup, subnet calculator and result
# save to storage. Pure cores live in akn_net_toolkit; the lwIP/esp_wifi port
# is the only radio caller.
idf_component_register(SRCS "app_net_toolkit.c" "nettool_tick.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_log
             akn_storage akn_net_toolkit
    WHOLE_ARCHIVE)
