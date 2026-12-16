# The emulator firmware-update test image (ADR-0044, TASKS.md STARK-1506).
#
# esp-emu models no USB OTG device, so the firmware-update scenarios (test/emu/fwupdate/*.toml)
# run this image instead of the production one. It builds the repository's own main, every app and
# every component — with exactly one substitution: stark_usb_msc from ./components (a fake host
# that puts a seeded file in place as firmware.bin when the app arms the update). Same sdkconfig
# defaults and the same partition table as production: the dual-OTA layout is the real one, and
# the fwstage volume is flashed with the seed stage.py makes from this image's own binary.
cmake_minimum_required(VERSION 3.22.1)

get_filename_component(STARK_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

file(GLOB stark_components LIST_DIRECTORIES true "${STARK_ROOT}/components/*")
file(GLOB stark_apps LIST_DIRECTORIES true "${STARK_ROOT}/apps/app_*")
list(FILTER stark_components EXCLUDE REGEX "/stark_usb_msc$")    # the one substitution
set(EXTRA_COMPONENT_DIRS
    ${stark_components}
    ${stark_apps}
    "${STARK_ROOT}/main"
    "${CMAKE_CURRENT_LIST_DIR}/components/stark_usb_msc"
)
set(SDKCONFIG_DEFAULTS "${STARK_ROOT}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(stark-one-emu-fwupdate)

# The fwstage volume's seed: made from this image's own binary once it is built, then flashed.
set(fw_seed_dir "${CMAKE_BINARY_DIR}/fwstage_seed")
idf_build_get_property(python PYTHON)
# NOTE: a target, not a file rule: the project binary is produced by the gen_project_binary target,
# which declares no output this directory can depend on. It re-runs on every build (a few ms).
add_custom_target(fw_seed
    COMMAND ${python} "${CMAKE_CURRENT_LIST_DIR}/stage.py"
            "${CMAKE_BINARY_DIR}/${PROJECT_NAME}.bin" "${fw_seed_dir}"
    VERBATIM)
add_dependencies(fw_seed gen_project_binary)
fatfs_create_spiflash_image(fwstage "${fw_seed_dir}" FLASH_IN_PROJECT)
add_dependencies(fatfs_fwstage_bin fw_seed)

set(STARK_EXTRA_STRICT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/stark_usb_msc")
include(${STARK_ROOT}/cmake/stark_flags.cmake)
