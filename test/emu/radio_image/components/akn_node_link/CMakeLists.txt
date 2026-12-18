# Test substitute for components/akn_node_link (AKN-0030, ADR-0077): the pure
# Node Link core from the production component plus a fake ESP-NOW port that
# answers PING/STATUS/SCAN_REQ/DEAUTH_REQ/BEACON_START/BEACON_STOP with canned
# node replies, so the radio test image runs the Node: Link app end to end
# without esp_now or a radio. Test image only; nothing starts at boot.
idf_component_register(
    SRCS
        "node_link_port_fake.c"
        "../../../../../components/akn_node_link/node_link.c"
    INCLUDE_DIRS
        "../../../../../components/akn_node_link/include"
    REQUIRES
        akn_err
        akn_node_proto
)
