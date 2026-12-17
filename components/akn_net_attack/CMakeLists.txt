# Network attack core (TASKS.md AKN-0022, ADR-0071): pure raw-L2 codecs
# (802.11 data frame builder/parser with LLC/SNAP and QoS/HT offsets, ARP
# request/reply codec) and the pure ARP poisoning/restore controller with
# bounded interval/duration, forwarding and counters (host-tested);
# port/net_attack_port.c is the only esp_wifi caller (unassociated
# WIFI_MODE_STA, raw esp_wifi_80211_tx, promiscuous RX queue, symmetric
# open/close; nothing starts at boot).
# L3 — pure cores stay host-testable with no ESP-IDF header.
idf_component_register(
    SRCS
        "net_l2.c"
        "net_arp.c"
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
