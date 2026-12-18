# Node Link (TASKS.md AKN-0030, ADR-0077): pure main-side ESP-NOW helper-node
# client core (node_link.c: node table, tx queue/seq/retry matching, discovery,
# STATUS/SCAN/DEAUTH/BEACON state machines; no ESP-IDF header, host-tested) +
# port/node_link_port.c, the only esp_now_* caller in the main firmware
# (unassociated WIFI_MODE_STA, lazy open, symmetric close, broadcast + unicast
# peers up to 20, RX queue; nothing starts at boot).
# L3 — pure core stays host-testable with no ESP-IDF header.
idf_component_register(
    SRCS
        "node_link.c"
        "port/node_link_port.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
        akn_node_proto
    PRIV_REQUIRES
        esp_wifi
        esp_event
        esp_timer
        freertos
)
