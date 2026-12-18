cmake_minimum_required(VERSION 3.22.1)

# Firmware version from git describe, fallback to "dev"
find_package(Git QUIET)
if(GIT_FOUND)
    execute_process(
        COMMAND ${GIT_EXECUTABLE} describe --tags --always --dirty
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        OUTPUT_VARIABLE AKN_FIRMWARE_VERSION
        OUTPUT_STRIP_TRAILING_WHITESPACE
        RESULT_VARIABLE GIT_RESULT
    )
    if(NOT GIT_RESULT EQUAL 0)
        set(AKN_FIRMWARE_VERSION "dev")
    endif()
else()
    set(AKN_FIRMWARE_VERSION "dev")
endif()

# Build timestamp (UTC)
string(TIMESTAMP AKN_BUILD_TIMESTAMP "%Y-%m-%dT%H:%M:%SZ" UTC)

# Generate version header in binary dir
get_filename_component(MAIN_DIR ${CMAKE_CURRENT_LIST_FILE} DIRECTORY)
configure_file(
    ${MAIN_DIR}/akn_version.h.in
    ${CMAKE_CURRENT_BINARY_DIR}/akn_version.h
)

idf_component_register(
    SRCS
        akn_main.c
        app_registry.c
        storage_ui.c
        module_bridge.c
        power_bridge.c
        settings_apply.c
        selftest_checks.c
        selftest_export.c
        selftest_sha256.c
        selftest_target.c
    INCLUDE_DIRS
        "."
        ${CMAKE_CURRENT_BINARY_DIR}
    REQUIRES
        akn_err
        akn_log
        akn_app
        akn_board
        akn_buzzer
        akn_cli
        akn_diag
        akn_display
        akn_event
        akn_fwupdate
        akn_hal
        akn_input
        akn_ir
        akn_lab
        akn_lf
        akn_module
        akn_module_transport
        akn_nfc
        akn_power
        akn_settings
        akn_storage
        akn_webui
        akn_subghz
        akn_ble
        akn_ble_attack
        akn_wifi
        akn_wifi_attack
        akn_ui
        spi_flash
)