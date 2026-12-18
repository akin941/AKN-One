# The emulator firmware-update test image (ADR-0044, TASKS.md AKN-1506).
#
# esp-emu models no USB OTG device, so the firmware-update scenarios (test/emu/fwupdate/*.toml)
# run this image instead of the production one. It builds the repository's own main, every app and
# every component — with exactly one substitution: akn_usb_msc from ./components (a fake host
# that puts a seeded file in place as firmware.bin when the app arms the update). Same sdkconfig
# defaults and the same partition table as production: the dual-OTA layout is the real one, and
# the fwstage volume is flashed with the seed stage.py makes from this image's own binary.
cmake_minimum_required(VERSION 3.22.1)

get_filename_component(AKN_ROOT "${CMAKE_CURRENT_LIST_DIR}/../../.." ABSOLUTE)

file(GLOB akn_components LIST_DIRECTORIES true "${AKN_ROOT}/components/*")
file(GLOB akn_apps LIST_DIRECTORIES true "${AKN_ROOT}/apps/app_*")
list(FILTER akn_components EXCLUDE REGEX "/akn_usb_msc$")    # the one substitution
set(EXTRA_COMPONENT_DIRS
    ${akn_components}
    ${akn_apps}
    "${AKN_ROOT}/main"
    "${CMAKE_CURRENT_LIST_DIR}/components/akn_usb_msc"
)
set(SDKCONFIG_DEFAULTS "${AKN_ROOT}/sdkconfig.defaults")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(akn-one-emu-fwupdate)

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
# The fwstage volume holds two full copies of the app plus the 64 KB wrong-project file in
# production's 4 MB partition (ADR-0044: the partition table is production's, unchanged). With
# the IDF image default of two FAT tables and 512 root entries the FAT overhead leaves less data
# space than the seed needs (wl_fatfsgen: No free cluster available). One FAT table and 128 root
# entries fit the same seed with the same 512-byte sector size and wear levelling; only the
# volume's own formatting differs.
partition_table_get_partition_info(fwstage_size "--partition-name fwstage" "size")
if(NOT fwstage_size)
    message(FATAL_ERROR "fwupdate image: partition 'fwstage' not found in the partition table")
endif()
if("${CONFIG_FATFS_SECTOR_512}")
    set(fwstage_sector_size 512)
elseif("${CONFIG_FATFS_SECTOR_1024}")
    set(fwstage_sector_size 1024)
elseif("${CONFIG_FATFS_SECTOR_2048}")
    set(fwstage_sector_size 2048)
else()
    set(fwstage_sector_size 4096)
endif()
if("${CONFIG_FATFS_LFN_NONE}")
    set(fwstage_long_names)
else()
    set(fwstage_long_names --long_name_support)
endif()
set(fwstage_image "${CMAKE_BINARY_DIR}/fwstage.bin")
add_custom_target(fatfs_fwstage_bin ALL
    COMMAND ${python} "$ENV{IDF_PATH}/components/fatfs/wl_fatfsgen.py"
            "${fw_seed_dir}"
            ${fwstage_long_names}
            --use_default_datetime
            --fat_count=1
            --root_entry_count=128
            --partition_size ${fwstage_size}
            --output_file "${fwstage_image}"
            --sector_size "${fwstage_sector_size}"
    VERBATIM)
set_property(DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}" APPEND PROPERTY
    ADDITIONAL_CLEAN_FILES "${fwstage_image}")
esp_partition_register_target(fwstage "${fwstage_image}"
    DEPENDS fatfs_fwstage_bin FLASH_IN_PROJECT)
add_dependencies(fatfs_fwstage_bin fw_seed)

set(AKN_EXTRA_STRICT_DIRS "${CMAKE_CURRENT_LIST_DIR}/components/akn_usb_msc")
include(${AKN_ROOT}/cmake/akn_flags.cmake)
