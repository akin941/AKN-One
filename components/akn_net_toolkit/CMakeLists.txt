# Network Toolkit core (TASKS.md AKN-0016/AKN-0017, ADR-0065/ADR-0066): pure
# subnet math, bounded sweep/port-scan plans, DNS A/AAAA/PTR codec,
# connection/operation state machines, result formatting, the `akn-net 1`
# report formatter, the bounded HTTP/1.1 core and the TLS metadata
# formatter (host-tested); port/net_toolkit_port.c is the only
# esp_wifi/esp_netif/lwIP/mbedTLS caller (STA only, lazy open, idle on close;
# HTTP/HTTPS GET/HEAD and TLS inspection with verification off — no trust
# store changes).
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
        "net_http.c"
        "net_tls_fmt.c"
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
        mbedtls
)
