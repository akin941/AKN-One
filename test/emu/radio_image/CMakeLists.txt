# The emulator radio test image (ADR-0032, TASKS.md AKN-1007; AKN-0010/ADR-0053).
#
# esp-emu models no BLE controller and no 802.11 RF (ADR-0031 §6), so the radio
# scenarios (test/emu/radio/*.toml) run this image instead of the production one.
# It builds the repository's own main, every app and every component — with
# exactly nine substitutions: akn_wifi_transport and akn_ble_transport from
# ./components (test-only fakes that inject spec-derived frames and adverts),
# akn_ble_attack from ./components (the BLE advertising port's fake seam,
# ADR-0053), akn_ble_gatt from ./components (the GATT client port's fake seam,
# ADR-0062), akn_net_toolkit from ./components (the station/lwIP port's fake
# socket seam, ADR-0065), akn_net_attack from ./components (the raw-L2 ARP
# attack port's fake seam, ADR-0071), akn_node_link from ./components (the ESP-NOW
# Node Link port's fake seam, ADR-0077), akn_wifi_attack from ./components (the
# WPS air port's fake seam, ADR-0082), and akn_storage_medium (ADR-0033) built
# from the storage image's own directory, so the Wi-Fi capture's card path runs
# end to end on one source of that fake. It is a separate image from the storage
# test image on purpose: the storage image's five-substitution contract
# (ADR-0023) is unchanged, and each image is checked against its own allowlist
# by scripts/check_emu_image.py. Same sdkconfig defaults as production;
# ./partitions.csv is the production table plus the medium's `emufat` row and
# nothing else (check_emu_image.py enforces it).
cmake_minimum_required(VERSION 3.22.1)

get_filename_component(AKN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

file(GLOB akn_components LIST_DIRECTORIES true "${AKN_ROOT}/components/*")
file(GLOB akn_apps LIST_DIRECTORIES true "${AKN_ROOT}/apps/app_*")
list(FILTER akn_components EXCLUDE REGEX "/akn_wifi_transport$") # substitution 1 (ADR-0032)
list(FILTER akn_components EXCLUDE REGEX "/akn_ble_transport$")  # substitution 2 (ADR-0032)
list(FILTER akn_components EXCLUDE REGEX "/akn_ble_attack$")     # substitution 3 (ADR-0053)
list(FILTER akn_components EXCLUDE REGEX "/akn_ble_gatt$")       # substitution 5 (ADR-0062)
list(FILTER akn_components EXCLUDE REGEX "/akn_net_toolkit$")    # substitution 6 (ADR-0065)
list(FILTER akn_components EXCLUDE REGEX "/akn_net_attack$")     # substitution 7 (ADR-0071)
list(FILTER akn_components EXCLUDE REGEX "/akn_node_link$")      # substitution 8 (ADR-0077)
list(FILTER akn_components EXCLUDE REGEX "/akn_wifi_attack$")    # substitution 9 (ADR-0082)
list(FILTER akn_components EXCLUDE REGEX "/akn_storage_medium$") # substitution 4 (ADR-0033)
set(EXTRA_COMPONENT_DIRS
    ${akn_components}
    ${akn_apps}
    "${AKN_ROOT}/main"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_wifi_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_ble_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_ble_attack"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_ble_gatt"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_net_toolkit"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_net_attack"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_node_link"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_wifi_attack"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/akn_storage_medium"
)
set(SDKCONFIG_DEFAULTS "${AKN_ROOT}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(akn-one-emu-radio)

# The medium's FAT volume (ADR-0033) starts as a card that already holds one
# earlier survey, so a capture's number continues from it (wifi_0041 -> 0042).
fatfs_create_spiflash_image(emufat "${CMAKE_CURRENT_LIST_DIR}/seed" FLASH_IN_PROJECT)

set(AKN_EXTRA_STRICT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/akn_wifi_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_ble_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_ble_attack"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_ble_gatt"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_net_toolkit"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_net_attack"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_node_link"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_wifi_attack"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/akn_storage_medium")
include(${AKN_ROOT}/cmake/akn_flags.cmake)
