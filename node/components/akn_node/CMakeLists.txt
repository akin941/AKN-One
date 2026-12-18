# akn_node — ESP32-C3 ESP-NOW helper-node firmware (AKN-0029, ADR-0076).
# node_radio.c: the only esp_wifi caller (unassociated STA, raw TX, scan).
# node_espnow.c: the only esp_now caller (broadcast peer, recv queue, send).
# node_cmd.c: pure command/state logic over the shared protocol + radio.
# node_main.c: boot and the 5 ms loop (queue drain + timer tick).
# The repository's pure cores are compiled in without changes and include no
# ESP-IDF header. akn_node_proto is its own IDF component (EXTRA_COMPONENT_DIRS
# in node/CMakeLists.txt) and comes in through REQUIRES; dot11_mgmt.c has no
# component here (akn_wifi_attack is the S3 firmware's), so it is compiled
# directly.
set(AKN_NODE_SHARED_PURE
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi_attack/dot11_mgmt.c")

idf_component_register(
    SRCS
        "node_main.c"
        "node_radio.c"
        "node_espnow.c"
        "node_cmd.c"
        ${AKN_NODE_SHARED_PURE}
    INCLUDE_DIRS
        "include"
        "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi_attack/include"
    REQUIRES
        akn_node_proto
        akn_err
        esp_wifi
        esp_event
        esp_timer
        nvs_flash
    PRIV_REQUIRES
        freertos
)

# Same strict warnings as the AKN main firmware (cmake/akn_flags.cmake). -Wundef
# is deliberately absent: ESP-IDF's public headers test unset CONFIG_ symbols
# with #if; the host suite keeps -Wundef for the pure cores.
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wall -Wextra -Werror -Wshadow -Wconversion -Wdouble-promotion)
