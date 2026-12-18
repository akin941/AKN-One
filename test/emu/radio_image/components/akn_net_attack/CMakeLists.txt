# Test substitute for components/akn_net_attack (AKN-0022/0023, ADR-0071/0072):
# the pure raw-L2/ARP/IP/UDP/DNS/DHCP cores from the production component plus
# a fake raw-L2 port (no esp_wifi, no raw TX, no promiscuous RX), so the radio
# test image runs the Net: ARP Spoof and Net: DNS/DHCP apps against counted
# TX/RX. Test image only; nothing starts at boot.
idf_component_register(
    SRCS
        "net_attack_port_fake.c"
        "../../../../../components/akn_net_attack/net_l2.c"
        "../../../../../components/akn_net_attack/net_arp.c"
        "../../../../../components/akn_net_attack/net_ip_udp.c"
        "../../../../../components/akn_net_attack/net_dns_spoof.c"
        "../../../../../components/akn_net_attack/net_dhcp_flood.c"
    INCLUDE_DIRS
        "../../../../../components/akn_net_attack/include"
    REQUIRES
        akn_err
)
