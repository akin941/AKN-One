# Test substitute for components/akn_net_toolkit (AKN-0016/AKN-0017,
# ADR-0065/ADR-0066): the pure network cores from the production component
# plus a fake station/socket/TLS port (no esp_wifi, esp_netif, lwIP sockets
# or mbedTLS), so the radio test image runs the Net: Toolkit app against
# canned connect/ping/ARP/port/DNS/HTTP/TLS results.
# Test image only; nothing starts at boot.
idf_component_register(
    SRCS
        "net_toolkit_port_fake.c"
        "../../../../../components/akn_net_toolkit/net_subnet.c"
        "../../../../../components/akn_net_toolkit/net_portscan.c"
        "../../../../../components/akn_net_toolkit/net_dns_codec.c"
        "../../../../../components/akn_net_toolkit/net_conn.c"
        "../../../../../components/akn_net_toolkit/net_op.c"
        "../../../../../components/akn_net_toolkit/net_fmt.c"
        "../../../../../components/akn_net_toolkit/net_report.c"
        "../../../../../components/akn_net_toolkit/net_http.c"
        "../../../../../components/akn_net_toolkit/net_tls_fmt.c"
    INCLUDE_DIRS
        "../../../../../components/akn_net_toolkit/include"
    REQUIRES
        akn_err
)
