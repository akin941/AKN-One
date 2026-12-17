# The emulator storage test image (ADR-0018 §3, TASKS.md AKN-0201).
#
# esp-emu models no SD card, so storage scenarios (test/emu/storage/*.toml)
# run this image instead of the production one. It builds the repository's
# own main, every app and every component — with exactly five substitutions
# from ./components: akn_storage_medium (a FAT volume on an internal flash
# partition instead of a microSD), akn_nfc_transport and akn_module_transport
# (the test-only fakes in test/fake instead of the I2C bus),
# akn_subghz_transport (the test-only fake CC1101 instead of the module SPI
# bus and GDO pins) and akn_lab_transport (the test-only pad model instead of
# the lab's GPIO calls; ADR-0023, the last allowed one).
# scripts/check_emu_image.py proves in CI that nothing else differs.
cmake_minimum_required(VERSION 3.22.1)

get_filename_component(AKN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

file(GLOB akn_components LIST_DIRECTORIES true "${AKN_ROOT}/components/*")
file(GLOB akn_apps LIST_DIRECTORIES true "${AKN_ROOT}/apps/app_*")
list(FILTER akn_components EXCLUDE REGEX "/akn_storage_medium$") # substitution 1 (ADR-0018)
list(FILTER akn_components EXCLUDE REGEX "/akn_nfc_transport$")  # substitution 2 (ADR-0020)
list(FILTER akn_components EXCLUDE REGEX "/akn_module_transport$")  # substitution 3 (ADR-0021)
list(FILTER akn_components EXCLUDE REGEX "/akn_subghz_transport$")  # substitution 4 (ADR-0022)
list(FILTER akn_components EXCLUDE REGEX "/akn_lab_transport$")  # substitution 5 (ADR-0023)
set(EXTRA_COMPONENT_DIRS
    ${akn_components}
    ${akn_apps}
    "${AKN_ROOT}/main"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_storage_medium"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_nfc_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_module_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_subghz_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_lab_transport"
)
# The production defaults, unchanged; the partition table is found next to
# this file (partitions.csv = production table + the test FAT partition).
set(SDKCONFIG_DEFAULTS "${AKN_ROOT}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(akn-one-emu-storage)

# The FAT volume starts with the spec-derived lab signals (AKN-0306,
# ADR-0019 §5) — like a user's card that already holds captures. Generated
# by scripts/gen_ir_vectors.py; test image only.
fatfs_create_spiflash_image(emufat "${CMAKE_CURRENT_LIST_DIR}/seed" FLASH_IN_PROJECT)

set(AKN_EXTRA_STRICT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/akn_storage_medium"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_nfc_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_module_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_subghz_transport"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_lab_transport")
include(${AKN_ROOT}/cmake/akn_flags.cmake)
