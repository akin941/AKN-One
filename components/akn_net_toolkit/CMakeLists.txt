# Network Toolkit core (TASKS.md AKN-0016, ADR-0065): pure subnet math,
# bounded sweep/port-scan plans, DNS A/AAAA/PTR codec, connection state
# machine, operation state machine, result formatting and the `akn-net 1`
# report formatter (host-tested); port/net_toolkit_port.c is the only
# esp_wifi/esp_netif/lwIP caller (STA only, lazy open, idle on close).
# L3 — pure cores stay host-testable with no ESP-IDF/lwIP header.
idf_component_register(
    SRCS
        "net_subnet.c"
        "net_portscan.c"
        "net_dns_codec.c"
        "net_conn.c"
        "net_op.c"
        "net_fmt.c"
        "net_report.c"
        "port/net_toolkit_port.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        esp_wifi
        esp_event
        esp_netif
        lwip
        esp_timer
        freertos
)
