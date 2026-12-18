# node_proto.c: pure ESP-NOW helper-node wire protocol v1 (AKN-0029, ADR-0076) —
# host-tested, no ESP-IDF header. Shared by the C3 node firmware and the main
# firmware's future Node Link port (AKN-0030).
idf_component_register(
    SRCS
        "node_proto.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        akn_err
)
