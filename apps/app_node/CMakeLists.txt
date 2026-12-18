# Node: Link (TASKS.md AKN-0030, ADR-0077): ESP-NOW helper-node discovery and
# commands over components/akn_node_link. Flow: lab-only warning -> open the
# link (single radio: node link owns Wi-Fi) -> Discover nodes (broadcast PING,
# 3 s window) -> node list -> Ping / Status / Scan APs / Deauth / Beacon spam
# with explicit confirmations, bounded durations and DEAUTH_DONE / ACK
# results; passive PMKID capture with .22000 export (AKN-0032). Exit releases the S3 radio while a running node command continues
# to its own bound (node keeps running; radio released). Logs carry numbers
# and state labels only, never SSIDs or MACs.
idf_component_register(SRCS "app_node.c" "node_tick.c" "node_pmkid_save.c"
    REQUIRES akn_app akn_ui akn_event akn_input akn_buzzer akn_hal akn_log
             akn_node_link akn_ble akn_storage
    WHOLE_ARCHIVE)
