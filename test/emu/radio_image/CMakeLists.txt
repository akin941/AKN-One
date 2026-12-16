# The emulator radio test image (ADR-0032, TASKS.md STARK-1007).
#
# esp-emu models no BLE controller and no 802.11 RF (ADR-0031 §6), so the radio
# scenarios (test/emu/radio/*.toml) run this image instead of the production one.
# It builds the repository's own main, every app and every component — with
# exactly three substitutions: stark_wifi_transport and stark_ble_transport from
# ./components (test-only fakes that inject spec-derived frames and adverts), and
# stark_storage_medium (ADR-0033) built from the storage image's own directory, so
# the Wi-Fi capture's card path runs end to end on one source of that fake. It is
# a separate image from the storage test image on purpose: the storage image's
# five-substitution contract (ADR-0023) is unchanged, and each image is checked
# against its own allowlist by scripts/check_emu_image.py. Same sdkconfig
# defaults as production; ./partitions.csv is the production table plus the
# medium's `emufat` row and nothing else (check_emu_image.py enforces it).
cmake_minimum_required(VERSION 3.22.1)

get_filename_component(STARK_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

file(GLOB stark_components LIST_DIRECTORIES true "${STARK_ROOT}/components/*")
file(GLOB stark_apps LIST_DIRECTORIES true "${STARK_ROOT}/apps/app_*")
list(FILTER stark_components EXCLUDE REGEX "/stark_wifi_transport$") # substitution 1 (ADR-0032)
list(FILTER stark_components EXCLUDE REGEX "/stark_ble_transport$")  # substitution 2 (ADR-0032)
list(FILTER stark_components EXCLUDE REGEX "/stark_storage_medium$") # substitution 3 (ADR-0033)
set(EXTRA_COMPONENT_DIRS
    ${stark_components}
    ${stark_apps}
    "${STARK_ROOT}/main"
    "${CMAKE_CURRENT_LIST_DIR}/components/stark_wifi_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/stark_ble_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/stark_storage_medium"
)
set(SDKCONFIG_DEFAULTS "${STARK_ROOT}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(stark-one-emu-radio)

# The medium's FAT volume (ADR-0033) starts as a card that already holds one
# earlier survey, so a capture's number continues from it (wifi_0041 -> 0042).
fatfs_create_spiflash_image(emufat "${CMAKE_CURRENT_LIST_DIR}/seed" FLASH_IN_PROJECT)

set(STARK_EXTRA_STRICT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/stark_wifi_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/stark_ble_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/stark_storage_medium")
include(${STARK_ROOT}/cmake/stark_flags.cmake)
