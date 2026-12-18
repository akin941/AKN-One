# Network attack core (TASKS.md AKN-0022/0023, ADR-0071/0072): pure raw-L2
# codecs (802.11 data frame builder/parser with LLC/SNAP and QoS/HT offsets,
# ARP request/reply codec, IPv4/UDP header codec, DNS spoof parser/builder,
# DHCPDISCOVER builder and randomized local-admin MAC generator), the pure
# ARP poisoning/restore controller and the DNS-spoof wrapper controller, and
# the bounded DHCP starvation controller (host-tested); port/net_attack_port.c
# is the only esp_wifi caller (unassociated WIFI_MODE_STA, raw
# esp_wifi_80211_tx, promiscuous RX queue, symmetric open/close; nothing
# starts at boot).
# L3 — pure cores stay host-testable with no ESP-IDF header.
idf_component_register(
    SRCS
        "net_l2.c"
        "net_arp.c"
        "net_ip_udp.c"
        "net_dns_spoof.c"
        "net_dhcp_flood.c"
        "port/net_attack_port.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        esp_wifi
        esp_event
        esp_timer
        freertos
)
