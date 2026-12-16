# The emulator USB test image (ADR-0037, TASKS.md STARK-1204).
#
# esp-emu models no USB OTG device, so the USB-HID scenarios (test/emu/usb/*.toml) run this
# image instead of the production one. It builds the repository's own main, every app and every
# component — with exactly two substitutions: stark_usb_transport from ./components (a
# test-only fake host that receives the keyboard reports and decodes them), and
# stark_storage_medium built from the storage image's own directory (one source for the card's
# fake). The other images' contracts are unchanged; each image is checked against its own
# allowlist by scripts/check_emu_image.py. Same sdkconfig defaults as production;
# ./partitions.csv is the production table plus the medium's `emufat` row and nothing else.
cmake_minimum_required(VERSION 3.22.1)

get_filename_component(STARK_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

file(GLOB stark_components LIST_DIRECTORIES true "${STARK_ROOT}/components/*")
file(GLOB stark_apps LIST_DIRECTORIES true "${STARK_ROOT}/apps/app_*")
list(FILTER stark_components EXCLUDE REGEX "/stark_usb_transport$")    # substitution 1
list(FILTER stark_components EXCLUDE REGEX "/stark_storage_medium$")   # substitution 2
set(EXTRA_COMPONENT_DIRS
    ${stark_components}
    ${stark_apps}
    "${STARK_ROOT}/main"
    "${CMAKE_CURRENT_LIST_DIR}/components/stark_usb_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/stark_storage_medium"
)
set(SDKCONFIG_DEFAULTS "${STARK_ROOT}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(stark-one-emu-usb)

# The medium's FAT volume: an empty logs/ directory, so the first record is hid_0001.
fatfs_create_spiflash_image(emufat "${CMAKE_CURRENT_LIST_DIR}/seed" FLASH_IN_PROJECT)

set(STARK_EXTRA_STRICT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/stark_usb_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/stark_storage_medium")
include(${STARK_ROOT}/cmake/stark_flags.cmake)
