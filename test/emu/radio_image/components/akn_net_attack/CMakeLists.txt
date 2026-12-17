# Test substitute for components/akn_net_attack (AKN-0022, ADR-0071): the
# pure raw-L2/ARP cores from the production component plus a fake raw-L2 port
# (no esp_wifi, no raw TX, no promiscuous RX), so the radio test image runs
# the Net: ARP Spoof app against counted TX/RX. Test image only; nothing
# starts at boot.
idf_component_register(
    SRCS
        "net_attack_port_fake.c"
        "../../../../../components/akn_net_attack/net_l2.c"
        "../../../../../components/akn_net_attack/net_arp.c"
    INCLUDE_DIRS
        "../../../../../components/akn_net_attack/include"
    REQUIRES
        akn_err
)
