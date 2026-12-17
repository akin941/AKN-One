# The emulator USB test image (ADR-0037, TASKS.md AKN-1204; AKN-0003/ADR-0051).
#
# esp-emu models no USB OTG device, so the USB-HID scenarios (test/emu/usb/*.toml) run this
# image instead of the production one. It builds the repository's own main, every app and every
# component — with exactly three substitutions: akn_usb_transport from ./components (a
# test-only fake host that receives the keyboard reports and decodes them), akn_usb_msc from
# ./components (a modelled volume host for the Storage app's USB export, AKN-0003), and
# akn_storage_medium built from the storage image's own directory (one source for the card's
# fake). The other images' contracts are unchanged; each image is checked against its own
# allowlist by scripts/check_emu_image.py. Same sdkconfig defaults as production;
# ./partitions.csv is the production table plus the medium's `emufat` row and nothing else.
cmake_minimum_required(VERSION 3.22.1)

get_filename_component(AKN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

file(GLOB akn_components LIST_DIRECTORIES true "${AKN_ROOT}/components/*")
file(GLOB akn_apps LIST_DIRECTORIES true "${AKN_ROOT}/apps/app_*")
list(FILTER akn_components EXCLUDE REGEX "/akn_usb_transport$")    # substitution 1
list(FILTER akn_components EXCLUDE REGEX "/akn_storage_medium$")   # substitution 2
list(FILTER akn_components EXCLUDE REGEX "/akn_usb_msc$")          # substitution 3
set(EXTRA_COMPONENT_DIRS
    ${akn_components}
    ${akn_apps}
    "${AKN_ROOT}/main"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_usb_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/akn_storage_medium"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_usb_msc"
)
set(SDKCONFIG_DEFAULTS "${AKN_ROOT}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(akn-one-emu-usb)

# The medium's FAT volume: an empty logs/ directory, so the first record is hid_0001.
fatfs_create_spiflash_image(emufat "${CMAKE_CURRENT_LIST_DIR}/seed" FLASH_IN_PROJECT)

set(AKN_EXTRA_STRICT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/akn_usb_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_usb_msc"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/akn_storage_medium")
include(${AKN_ROOT}/cmake/akn_flags.cmake)
