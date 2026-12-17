# The emulator LF test image (ADR-0035, TASKS.md AKN-1104).
#
# esp-emu has no 125 kHz coil and no 1-Wire line, so the LF scenarios
# (test/emu/lf/*.toml) run this image instead of the production one. It builds the
# repository's own main, every app and every component — with exactly three
# substitutions: akn_lf_transport from ./components (a test-only fake that replays
# spec-derived tag captures and drives a modelled 1-Wire bus), and akn_module_transport
# and akn_storage_medium built from the storage image's own directories (ADR-0035 §3),
# so the module's descriptor and the card come from one source of each fake. The storage
# image's five and the radio image's three are unchanged; each image is checked against its
# own allowlist by scripts/check_emu_image.py. Same sdkconfig defaults as production;
# ./partitions.csv is the production table plus the medium's `emufat` row and nothing else.
cmake_minimum_required(VERSION 3.22.1)

get_filename_component(AKN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

file(GLOB akn_components LIST_DIRECTORIES true "${AKN_ROOT}/components/*")
file(GLOB akn_apps LIST_DIRECTORIES true "${AKN_ROOT}/apps/app_*")
list(FILTER akn_components EXCLUDE REGEX "/akn_lf_transport$")     # substitution 1
list(FILTER akn_components EXCLUDE REGEX "/akn_module_transport$") # substitution 2
list(FILTER akn_components EXCLUDE REGEX "/akn_storage_medium$")   # substitution 3
set(EXTRA_COMPONENT_DIRS
    ${akn_components}
    ${akn_apps}
    "${AKN_ROOT}/main"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_lf_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/akn_module_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/akn_storage_medium"
)
set(SDKCONFIG_DEFAULTS "${AKN_ROOT}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(akn-one-emu-lf)

# The medium's FAT volume: an empty logs/ directory, so the first save is lf_0001.
fatfs_create_spiflash_image(emufat "${CMAKE_CURRENT_LIST_DIR}/seed" FLASH_IN_PROJECT)

set(AKN_EXTRA_STRICT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/akn_lf_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/akn_module_transport"
    "${CMAKE_CURRENT_LIST_DIR}/../storage_image/components/akn_storage_medium")
include(${AKN_ROOT}/cmake/akn_flags.cmake)
