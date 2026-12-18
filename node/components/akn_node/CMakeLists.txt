# akn_node — ESP32-C3 ESP-NOW helper-node firmware (AKN-0029, ADR-0076).
# node_radio.c: the only esp_wifi caller (unassociated STA, raw TX, scan).
# node_espnow.c: the only esp_now caller (broadcast peer, recv queue, send).
# node_ble.c: the only NimBLE/ble_gap caller (observer scan + broadcaster adv).
# node_cmd.c: pure command/state logic over the shared protocol + radios.
# node_pmkid.c: passive PMKID/handshake capture using pure eapol_core/wpa22000.
# node_main.c: boot and the 5 ms loop (queue drain + timer tick).
# The repository's pure cores are compiled in without changes and include no
# ESP-IDF header. akn_node_proto is its own IDF component (EXTRA_COMPONENT_DIRS
# in node/CMakeLists.txt) and comes in through REQUIRES; dot11_mgmt.c, the pure
# BLE adv builders/controller and the pure Wi-Fi EAPOL/22000/survey cores have
# no component here (akn_wifi_attack, akn_ble_attack and akn_wifi are the S3
# firmware's), so they are compiled directly.
set(AKN_NODE_SHARED_PURE
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi_attack/dot11_mgmt.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ble_attack/adv_build.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ble_attack/adv_policy.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ble_attack/ble_spam_ctrl.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi/eapol_core.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi/wpa22000.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi/survey.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi/dot11_frame.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi/sec_audit.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_nfc/rc522.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_nfc/nfc_ident.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_codec.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_nec.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_rc5.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_rc6.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_sirc.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_biphase.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_timing.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_symbols.c"
    "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/ir_tx_guard.c")

idf_component_register(
    SRCS
        "node_main.c"
        "node_radio.c"
        "node_espnow.c"
        "node_cmd.c"
        "node_ble.c"
        "node_pmkid.c"
        "node_nfc.c"
        "node_ir.c"
        ${AKN_NODE_SHARED_PURE}
    INCLUDE_DIRS
        "include"
        "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi_attack/include"
        "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ble_attack/include"
        "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_wifi/include"
        "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_nfc"
        "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_nfc/include"
        "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir"
        "${CMAKE_CURRENT_LIST_DIR}/../../../components/akn_ir/include"
    REQUIRES
        akn_node_proto
        akn_err
        esp_wifi
        esp_event
        esp_timer
        nvs_flash
        bt
    PRIV_REQUIRES
        freertos
        esp_driver_spi
        esp_driver_gpio
        esp_driver_rmt
)

# Same strict warnings as the AKN main firmware (cmake/akn_flags.cmake). -Wundef
# is deliberately absent: ESP-IDF's public headers test unset CONFIG_ symbols
# with #if; the host suite keeps -Wundef for the pure cores.
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wall -Wextra -Werror -Wshadow -Wconversion -Wdouble-promotion)
