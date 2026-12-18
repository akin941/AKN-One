# Host unit-test CMake project
# Standalone, no ESP-IDF. Compiles pure core sources with Unity.
# C11, -Wall -Wextra -Werror, sanitizers enabled by default.

cmake_minimum_required(VERSION 3.22.1)
project(akn_one_host_tests LANGUAGES C)

# --- C standard -------------------------------------------------------------
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Emit compile_commands.json so AC #2 ("no ESP-IDF include paths") can be
# verified against the actual compiler invocations, not just a directory grep.
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# --- Python 3 for the akncard fixture check (AKN-1403) -------------------
find_package(Python3 COMPONENTS Interpreter QUIET)
if(NOT Python3_EXECUTABLE)
    set(Python3_EXECUTABLE python3)
endif()

# --- Unity test framework (FetchContent, pinned tag) ------------------------
include(FetchContent)
FetchContent_Declare(
    unity
    GIT_REPOSITORY https://github.com/ThrowTheSwitch/Unity.git
    GIT_TAG        v2.5.2
    GIT_SHALLOW    TRUE
)
FetchContent_MakeAvailable(unity)

# --- Our strict flags (list, not string) ------------------------------------
set(OUR_WARNING_FLAGS
    -Wall
    -Wextra
    -Werror
    -Wshadow
    -Wconversion
    -Wundef
    -Wdouble-promotion
    -Wswitch-enum
    -Werror=switch-enum
    -fdiagnostics-color=always
)

set(OUR_SANITIZER_FLAGS
    -fsanitize=address,undefined
    -fno-sanitize-recover=all
    -fno-omit-frame-pointer
)

if(AKN_COVERAGE)
    set(OUR_COVERAGE_FLAGS --coverage)
else()
    set(OUR_COVERAGE_FLAGS "")
endif()

# Combine as list
set(OUR_C_FLAGS
    ${OUR_WARNING_FLAGS}
    ${OUR_SANITIZER_FLAGS}
    ${OUR_COVERAGE_FLAGS}
)

# --- Include directories ----------------------------------------------------
include_directories(
    ${CMAKE_CURRENT_SOURCE_DIR}/../..
    ${CMAKE_CURRENT_SOURCE_DIR}/support
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_err/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_board/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_hal/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_event/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_input/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_wifi_attack/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_ui/include
)

# --- Sources ----------------------------------------------------------------
set(OUR_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_err/akn_err.c
)

# --- Test executable --------------------------------------------------------
add_executable(run_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_err.c
    ${OUR_SOURCES}
)

# Apply strict flags as list to our test executable only.
# --coverage must be on the link line too (it pulls in the profiling
# runtime) or the link fails with undefined __llvm_gcov_* / __gcov_*
# symbols once AKN_COVERAGE is on.
target_compile_options(run_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})

# Link Unity
target_link_libraries(run_tests PRIVATE unity)

# --- akn_board_validate() tests --------------------------------------------
# Only akn_board.c (the pure, board-agnostic validation logic) — not
# board_devkitc1.c, which pulls in ESP-IDF drivers and is not host-testable.
add_executable(run_board_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_board.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_err/akn_err.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_board/akn_board.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/akn_board_host.c
)
target_compile_options(run_board_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_board_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_board_tests PRIVATE unity)

# --- akn_hal fake (host) tests ---------------------------------------------
# support/akn_hal_host.c implements components/akn_hal/include/akn_hal.h
# exactly — the same header akn_hal_esp.c implements (AKN-0007 AC #1).
add_executable(run_hal_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_hal.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_err/akn_err.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/akn_hal_host.c
)
target_compile_options(run_hal_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_hal_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_hal_tests PRIVATE unity)

# --- key GPIO levels -> raw bitmap (input_sample.c) ---------------------------
# The one piece of the input path the target emulator cannot drive: pin order
# and active-low polarity, against the fake HAL (docs/VALIDATION.md).
add_executable(run_input_sample_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_input_sample.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_err/akn_err.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_input/input_sample.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/akn_hal_host.c
)
target_include_directories(run_input_sample_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_input)
target_compile_options(run_input_sample_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_input_sample_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_input_sample_tests PRIVATE unity)

# --- akn_event core tests (AKN-0009) --------------------------------------
# Only the pure core; akn_err.c is not needed (the core never calls
# akn_err_str()).
add_executable(run_event_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_event.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_event/akn_event_core.c
)
target_compile_options(run_event_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_event_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_event_tests PRIVATE unity)

# --- akn_input core tests (AKN-0011) --------------------------------------
add_executable(run_input_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_input_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_input/input_core.c
)
target_compile_options(run_input_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_input_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_input_tests PRIVATE unity)

# --- akn_gfx core tests (AKN-0013) ----------------------------------------
# gfx_internal.h (the shared clip helper) is private to the component, so
# its directory is added for this target only.
add_executable(run_gfx_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_gfx.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/ppm_dump.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/gfx_surface.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/gfx_draw.c
)
target_include_directories(run_gfx_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx)
target_compile_options(run_gfx_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_gfx_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_gfx_tests PRIVATE unity)

# --- akn_gfx text tests (AKN-0014) ----------------------------------------
add_executable(run_text_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_text.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/ppm_dump.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/gfx_surface.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/gfx_draw.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/gfx_font.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/fonts/font_mono16.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/fonts/font_mono10.c
)
target_compile_options(run_text_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_text_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_text_tests PRIVATE unity)

# --- akn_display band-walk tests (AKN-0016) -------------------------------
# Only the pure band arithmetic; display_bands.h is component-private.
# --- text wrapping (AKN-0102) ------------------------------------------------
add_executable(run_wrap_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_wrap.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/ppm_dump.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/gfx_surface.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/gfx_draw.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/gfx_font.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx/fonts/font_mono16.c
)
target_include_directories(run_wrap_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_gfx)
target_compile_options(run_wrap_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_wrap_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_wrap_tests PRIVATE unity)

add_executable(run_display_band_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_display_bands.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_display/display_bands.c
)
target_include_directories(run_display_band_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_display)
target_compile_options(run_display_band_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_display_band_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_display_band_tests PRIVATE unity)

# --- akn_ui menu model tests (AKN-0018) -----------------------------------
add_executable(run_menu_model_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_menu_model.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_ui/ui_menu_model.c
)
target_compile_options(run_menu_model_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_menu_model_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_menu_model_tests PRIVATE unity)

# --- akn_app registry helper tests (AKN-0019) ------------------------------
# app_internal.h is component-private; akn_app.h pulls in akn_ui.h,
# which is host-includable.
add_executable(run_app_catalog_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_app_catalog.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_app/app_catalog.c
)
target_include_directories(run_app_catalog_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_app
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_app/include)
target_compile_options(run_app_catalog_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_app_catalog_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_app_catalog_tests PRIVATE unity)

# --- akn_ui format helper tests (AKN-0020) --------------------------------
add_executable(run_ui_format_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_format.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_ui/ui_format.c
)
target_compile_options(run_ui_format_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_format_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_format_tests PRIVATE unity)

# --- Enable testing ---------------------------------------------------------
enable_testing()
# --- UI damage set (AKN-0101) ------------------------------------------------
add_executable(run_ui_damage_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_damage.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_ui/ui_damage.c
)
target_compile_options(run_ui_damage_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_damage_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_damage_tests PRIVATE unity)

# --- Host UI test port (Tier 4B, docs/VALIDATION.md) -------------------------
# Production akn_ui / akn_app / akn_gfx sources on test backends of
# akn_display, akn_event, akn_buzzer and esp_log (test/host/port/). The
# shim headers in port/include (esp_log.h, sdkconfig.h) are seen only by this
# target — the pure-core tests above keep building with no ESP-IDF-shaped
# header on their include path (TESTING.md §2 rule 1).
set(AKN_COMPONENTS ${CMAKE_CURRENT_SOURCE_DIR}/../../components)
# The IR codec core for apps on the UI port, without coverage (the codec
# suites own that figure).
add_library(ir_core_nocov OBJECT ${AKN_COMPONENTS}/akn_ir/ir_timing.c
    ${AKN_COMPONENTS}/akn_ir/ir_nec.c ${AKN_COMPONENTS}/akn_ir/ir_codec.c
    ${AKN_COMPONENTS}/akn_ir/ir_biphase.c ${AKN_COMPONENTS}/akn_ir/ir_rc5.c
    ${AKN_COMPONENTS}/akn_ir/ir_rc6.c ${AKN_COMPONENTS}/akn_ir/ir_sirc.c
    ${AKN_COMPONENTS}/akn_ir/ir_raw.c ${AKN_COMPONENTS}/akn_ir/ir_names.c
    ${AKN_COMPONENTS}/akn_ir/ir_profile.c
    ${AKN_COMPONENTS}/akn_ir/ir_tx_guard.c)
target_include_directories(ir_core_nocov PRIVATE ${AKN_COMPONENTS}/akn_ir
    ${AKN_COMPONENTS}/akn_ir/include)
target_compile_options(ir_core_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})

set(UI_PORT_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_display.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_event.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_log.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_misc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_worker.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/akn_hal_host.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/ppm_dump.c
    ${AKN_COMPONENTS}/akn_err/akn_err.c
    ${AKN_COMPONENTS}/akn_event/akn_event_core.c
    ${AKN_COMPONENTS}/akn_gfx/gfx_surface.c
    ${AKN_COMPONENTS}/akn_gfx/gfx_draw.c
    ${AKN_COMPONENTS}/akn_gfx/gfx_font.c
    ${AKN_COMPONENTS}/akn_gfx/fonts/font_mono16.c
    ${AKN_COMPONENTS}/akn_gfx/fonts/font_mono10.c
    ${AKN_COMPONENTS}/akn_display/display_bands.c
    ${AKN_COMPONENTS}/akn_ui/ui_stack.c
    ${AKN_COMPONENTS}/akn_ui/ui_damage.c
    ${AKN_COMPONENTS}/akn_ui/ui_dialog.c
    ${AKN_COMPONENTS}/akn_ui/ui_dialog_layout.c
    ${AKN_COMPONENTS}/akn_ui/ui_statusbar.c
    ${AKN_COMPONENTS}/akn_ui/ui_menu.c
    ${AKN_COMPONENTS}/akn_ui/ui_menu_model.c
    ${AKN_COMPONENTS}/akn_ui/ui_format.c
    ${AKN_COMPONENTS}/akn_app/app_manager.c
    ${AKN_COMPONENTS}/akn_app/app_catalog.c
    ${AKN_COMPONENTS}/akn_app/app_fault.c
)
set(UI_PORT_INCLUDES
    ${CMAKE_CURRENT_SOURCE_DIR}/port/include
    ${AKN_COMPONENTS}/akn_ir/include
    ${AKN_COMPONENTS}/akn_module/include ${AKN_COMPONENTS}/akn_onewire/include
    ${CMAKE_CURRENT_SOURCE_DIR}/port
    ${CMAKE_CURRENT_SOURCE_DIR}/support
    ${AKN_COMPONENTS}/akn_log/include
    ${AKN_COMPONENTS}/akn_ui
    ${AKN_COMPONENTS}/akn_ui/include
    ${AKN_COMPONENTS}/akn_app
    ${AKN_COMPONENTS}/akn_app/include
    ${AKN_COMPONENTS}/akn_display
    ${AKN_COMPONENTS}/akn_display/include
    ${AKN_COMPONENTS}/akn_buzzer/include
    ${AKN_COMPONENTS}/akn_event/include
    ${AKN_COMPONENTS}/akn_input/include
    ${AKN_COMPONENTS}/akn_diag/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest
)
add_executable(run_ui_launcher_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_launcher.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_launcher_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_launcher_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_launcher_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_launcher_tests PRIVATE unity)

# The two-level launcher with the full 29-app registry on the 240x240 panel (AKN-0026).
add_executable(run_ui_narrow_launcher_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_narrow_launcher.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_narrow_launcher_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_narrow_launcher_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_narrow_launcher_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_narrow_launcher_tests PRIVATE unity)

# The real inspector on the UI port (AKN-0505) with a fake akn_module.
add_executable(run_ui_modules_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_modules.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_modules/app_modules.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_modules/modules_view.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_module.c
    ${AKN_COMPONENTS}/akn_module/module_desc.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_modules_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_modules)
target_compile_options(run_ui_modules_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_modules_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_modules_tests PRIVATE unity)

# caps_required on the UI port (AKN-0502).
add_executable(run_ui_app_caps_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_app_caps.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_app_caps_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_app_caps_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_app_caps_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_app_caps_tests PRIVATE unity)

# The real Display Test screen on the UI port (AKN-0102).
add_executable(run_ui_displaytest_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_displaytest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_displaytest/app_displaytest.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_displaytest_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_displaytest_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_displaytest_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_displaytest_tests PRIVATE unity)

# The real V0 app screens on the UI port: frame goldens (AKN-0103).
add_executable(run_ui_apps_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_apps.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_inputtest/app_inputtest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_buzzertest/app_buzzertest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_displaytest/app_displaytest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest_ir.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_ir.c
    $<TARGET_OBJECTS:ir_core_nocov>
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest_worker.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_apps_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_apps_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_apps_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_apps_tests PRIVATE unity)

# The dialog's pure layout (AKN-0105).
add_executable(run_dialog_layout_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_dialog_layout.c
    ${AKN_COMPONENTS}/akn_ui/ui_dialog_layout.c
    ${AKN_COMPONENTS}/akn_gfx/gfx_surface.c
    ${AKN_COMPONENTS}/akn_gfx/gfx_draw.c
    ${AKN_COMPONENTS}/akn_gfx/gfx_font.c
    ${AKN_COMPONENTS}/akn_gfx/fonts/font_mono16.c
    ${AKN_COMPONENTS}/akn_gfx/fonts/font_mono10.c
)
target_include_directories(run_dialog_layout_tests PRIVATE ${AKN_COMPONENTS}/akn_ui)
target_compile_options(run_dialog_layout_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_dialog_layout_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_dialog_layout_tests PRIVATE unity)

# The dialog on the UI port, through the real App Test (AKN-0105).
add_executable(run_ui_dialog_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_dialog.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest_ir.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_ir.c
    $<TARGET_OBJECTS:ir_core_nocov>
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest_worker.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_dialog_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_dialog_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_dialog_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_dialog_tests PRIVATE unity)

# Global navigation on the UI port (AKN-0106).
add_executable(run_ui_navigation_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_navigation.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest_ir.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_ir.c
    $<TARGET_OBJECTS:ir_core_nocov>
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest_worker.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_navigation_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_navigation_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_navigation_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_navigation_tests PRIVATE unity)

# The fault generation filter (AKN-0108).
add_executable(run_app_fault_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_app_fault.c
    ${AKN_COMPONENTS}/akn_app/app_fault.c
)
target_include_directories(run_app_fault_tests PRIVATE ${AKN_COMPONENTS}/akn_app
    ${AKN_COMPONENTS}/akn_app/include ${AKN_COMPONENTS}/akn_ui/include)
target_compile_options(run_app_fault_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_app_fault_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_app_fault_tests PRIVATE unity)

# Fault containment on the UI port, through the real App Test (AKN-0108).
add_executable(run_ui_fault_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_fault.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest_ir.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_ir.c
    $<TARGET_OBJECTS:ir_core_nocov>
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_apptest/app_apptest_worker.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_fault_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_fault_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_fault_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_fault_tests PRIVATE unity)

# akn_diag's pure core (AKN-0109).
add_executable(run_diag_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_diag_core.c
    ${AKN_COMPONENTS}/akn_diag/diag_core.c
)
target_include_directories(run_diag_core_tests PRIVATE ${AKN_COMPONENTS}/akn_diag
    ${AKN_COMPONENTS}/akn_diag/include)
target_compile_options(run_diag_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_diag_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_diag_core_tests PRIVATE unity)

# System monitor pure view model (AKN-0018).
add_executable(run_sysmon_view_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_sysmon_view.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_diagnostics/sysmon_view.c
    ${AKN_COMPONENTS}/akn_ui/ui_format.c
)
target_include_directories(run_sysmon_view_tests PRIVATE
    ${AKN_COMPONENTS}/akn_diag/include ${AKN_COMPONENTS}/akn_err/include
    ${AKN_COMPONENTS}/akn_ui/include ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_diagnostics)
target_compile_options(run_sysmon_view_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_sysmon_view_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_sysmon_view_tests PRIVATE unity)
add_test(NAME akn_sysmon_view_tests COMMAND run_sysmon_view_tests)

# akn_storage's pure mount state machine (AKN-0201). Built without
# ESP-IDF on the include path, which is what keeps storage_core.c pure.
add_executable(run_storage_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_storage_core.c
    ${AKN_COMPONENTS}/akn_storage/storage_core.c
)
target_include_directories(run_storage_core_tests PRIVATE ${AKN_COMPONENTS}/akn_storage
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(run_storage_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_storage_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_storage_core_tests PRIVATE unity)

# Storage on the UI port (AKN-0202): the status-bar glyph, the composition
# root's storage bridge and the real Storage app, with a settable akn_storage.
# akn_settings' pure core over a fake NVS, and the buzzer volume table (AKN-0204).
add_executable(run_settings_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_settings_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/fake_nvs.c
    ${AKN_COMPONENTS}/akn_settings/settings_core.c
)
target_include_directories(run_settings_core_tests PRIVATE ${AKN_COMPONENTS}/akn_settings
    ${AKN_COMPONENTS}/akn_settings/include)
target_compile_options(run_settings_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_settings_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_settings_core_tests PRIVATE unity)

add_executable(run_buzzer_volume_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_buzzer_volume.c
    ${AKN_COMPONENTS}/akn_buzzer/buzzer_volume.c
)
target_include_directories(run_buzzer_volume_tests PRIVATE ${AKN_COMPONENTS}/akn_buzzer)
target_compile_options(run_buzzer_volume_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_buzzer_volume_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_buzzer_volume_tests PRIVATE unity)

# The real Settings app on the UI port (AKN-0205), over the real settings
# core (built without coverage here: its own suite owns that figure).
add_library(settings_core_nocov OBJECT ${AKN_COMPONENTS}/akn_settings/settings_core.c)
target_include_directories(settings_core_nocov PRIVATE ${AKN_COMPONENTS}/akn_settings
    ${AKN_COMPONENTS}/akn_settings/include)
target_compile_options(settings_core_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})
add_executable(run_ui_settings_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_settings.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_settings/app_settings.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_settings.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/fake_nvs.c
    $<TARGET_OBJECTS:settings_core_nocov>
    $<TARGET_OBJECTS:storage_core_nocov>
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_settings_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_settings ${AKN_COMPONENTS}/akn_settings/include
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(run_ui_settings_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_settings_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_settings_tests PRIVATE unity)

# The log capture ring, the rotation plan and the log file writer (AKN-0206).
add_executable(run_log_ring_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_log_ring.c
    ${AKN_COMPONENTS}/akn_log/log_ring.c
)
target_include_directories(run_log_ring_tests PRIVATE ${AKN_COMPONENTS}/akn_log)
target_compile_options(run_log_ring_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_log_ring_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_log_ring_tests PRIVATE unity)

add_executable(run_log_rotate_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_log_rotate.c
    ${AKN_COMPONENTS}/akn_storage/log_rotate.c
)
target_include_directories(run_log_rotate_tests PRIVATE ${AKN_COMPONENTS}/akn_storage)
target_compile_options(run_log_rotate_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_log_rotate_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_log_rotate_tests PRIVATE unity)

# akn_ir's pure codec core (AKN-0301) against spec-derived vectors
# (scripts/gen_ir_vectors.py, ADR-0019 §3).
set(IR_CORE_SOURCES
    ${AKN_COMPONENTS}/akn_ir/ir_timing.c
    ${AKN_COMPONENTS}/akn_ir/ir_nec.c
    ${AKN_COMPONENTS}/akn_ir/ir_codec.c
    ${AKN_COMPONENTS}/akn_ir/ir_biphase.c
    ${AKN_COMPONENTS}/akn_ir/ir_rc5.c
    ${AKN_COMPONENTS}/akn_ir/ir_rc6.c
    ${AKN_COMPONENTS}/akn_ir/ir_sirc.c
    ${AKN_COMPONENTS}/akn_ir/ir_raw.c
    ${AKN_COMPONENTS}/akn_ir/ir_symbols.c
    ${AKN_COMPONENTS}/akn_ir/ir_capture.c
    ${AKN_COMPONENTS}/akn_ir/ir_tx_guard.c
    ${AKN_COMPONENTS}/akn_ir/ir_names.c
    ${AKN_COMPONENTS}/akn_ir/ir_profile.c
)
set(IR_INCLUDES ${AKN_COMPONENTS}/akn_ir ${AKN_COMPONENTS}/akn_ir/include
    ${CMAKE_CURRENT_SOURCE_DIR}/vectors)
foreach(ir_test ir_timing ir_nec ir_codecs ir_raw ir_symbols ir_tx_guard ir_names ir_profile)
    add_executable(run_${ir_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${ir_test}.c
        ${IR_CORE_SOURCES})
    target_include_directories(run_${ir_test}_tests PRIVATE ${IR_INCLUDES})
    target_compile_options(run_${ir_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${ir_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${ir_test}_tests PRIVATE unity)
    add_test(NAME akn_${ir_test}_tests COMMAND run_${ir_test}_tests)
endforeach()

# akn_nfc's pure core (AKN-0401…) against spec-derived vectors
# (scripts/gen_nfc_vectors.py, ADR-0020 §4).
set(NFC_CORE_SOURCES
    ${AKN_COMPONENTS}/akn_nfc/ndef.c
    ${AKN_COMPONENTS}/akn_nfc/pn532_frame.c
    ${AKN_COMPONENTS}/akn_nfc/pn532.c
    ${AKN_COMPONENTS}/akn_nfc/rc522.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_frontend.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_ident.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_type2.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_reader.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_poll.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_writer.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_dump.c
    ${AKN_COMPONENTS}/akn_nfc/mifare.c
)
# The test-only fake PN532 (ADR-0020 §3), shared with the emulator test image.
set(FAKE_PN532 ${CMAKE_CURRENT_SOURCE_DIR}/../fake/fake_pn532.c)
# The test-only fake MFRC522 (AKN-1603, ADR-0045): host tests only, no emulator model.
set(FAKE_RC522 ${CMAKE_CURRENT_SOURCE_DIR}/../fake/fake_rc522.c)
set(NFC_INCLUDES ${AKN_COMPONENTS}/akn_nfc ${AKN_COMPONENTS}/akn_nfc/include
    ${CMAKE_CURRENT_SOURCE_DIR}/vectors ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
foreach(nfc_test ndef pn532_frame pn532 nfc_ident nfc_type2 nfc_reader nfc_poll nfc_writer
        nfc_dump rc522 nfc_rc522 mifare)
    add_executable(run_${nfc_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${nfc_test}.c
        ${NFC_CORE_SOURCES} ${FAKE_PN532} ${FAKE_RC522})
    target_include_directories(run_${nfc_test}_tests PRIVATE ${NFC_INCLUDES})
    target_compile_options(run_${nfc_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${nfc_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${nfc_test}_tests PRIVATE unity)
    add_test(NAME akn_${nfc_test}_tests COMMAND run_${nfc_test}_tests)
endforeach()

# akn_wifi's pure cores (AKN-1001 dissector, AKN-1003 survey; ADR-0027)
# against spec-derived vectors. Only the pure cores; akn_err.c is not needed
# (they use the enum only). Each test names the source it exercises.
set(WIFI_INCLUDES ${AKN_COMPONENTS}/akn_wifi/include)
set(WIFI_SRC_dot11_frame ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c)
# AKN-0005: the passive RSN/WPA/WPS audit core.
set(WIFI_SRC_sec_audit ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c)
set(WIFI_SRC_wifi_survey ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c)
# AKN-0004: full-frame capture records/ring, channel/RSSI history and PCAP writer.
set(WIFI_SRC_capture_core ${AKN_COMPONENTS}/akn_wifi/capture_core.c)
set(WIFI_SRC_history_core ${AKN_COMPONENTS}/akn_wifi/history_core.c)
set(WIFI_SRC_pcap_writer ${AKN_COMPONENTS}/akn_wifi/pcap_writer.c
    ${AKN_COMPONENTS}/akn_wifi/capture_core.c)
set(WIFI_SRC_wifi_svc ${AKN_COMPONENTS}/akn_wifi/wifi_svc.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c ${AKN_COMPONENTS}/akn_wifi/capture_core.c
    ${AKN_COMPONENTS}/akn_wifi/history_core.c)
# AKN-1008 / AKN-0005: the survey file's Wi-Fi lines, names, read-back parser and checksum.
set(WIFI_SRC_wifi_log ${AKN_COMPONENTS}/akn_wifi/wifi_log.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c)
foreach(wifi_test dot11_frame sec_audit wifi_survey wifi_svc wifi_log capture_core history_core pcap_writer)
    add_executable(run_${wifi_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${wifi_test}.c
        ${WIFI_SRC_${wifi_test}})
    target_include_directories(run_${wifi_test}_tests PRIVATE ${WIFI_INCLUDES})
    target_compile_options(run_${wifi_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${wifi_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${wifi_test}_tests PRIVATE unity)
    add_test(NAME akn_${wifi_test}_tests COMMAND run_${wifi_test}_tests)
endforeach()

# akn_lf's pure 125 kHz decoders (AKN-1101, ADR-0034) against the vectors of
# scripts/gen_lf_vectors.py (test/fake/fake_lf_vectors.h), an independent Python reference.
set(LF_INCLUDES ${AKN_COMPONENTS}/akn_lf/include ${AKN_COMPONENTS}/akn_err/include
    ${AKN_COMPONENTS}/akn_module/include ${AKN_COMPONENTS}/akn_onewire/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
set(LF_SRC_em4100 ${AKN_COMPONENTS}/akn_lf/em4100.c ${AKN_COMPONENTS}/akn_lf/lf_demod.c)
# AKN-1102: HID FSK; it also runs the EM4100 vectors through hid_decode and back.
set(LF_SRC_hid_prox ${AKN_COMPONENTS}/akn_lf/hid_prox.c ${AKN_COMPONENTS}/akn_lf/em4100.c
    ${AKN_COMPONENTS}/akn_lf/lf_demod.c)
# AKN-1104: the module-owner decision (akn_module's types only, no akn_module code).
set(LF_SRC_lf_mod ${AKN_COMPONENTS}/akn_lf/lf_mod.c)
# AKN-1105: a read over the replayed captures and a scan over the modelled bus.
set(LF_SRC_lf_session ${AKN_COMPONENTS}/akn_lf/lf_session.c
    ${AKN_COMPONENTS}/akn_lf/em4100.c ${AKN_COMPONENTS}/akn_lf/hid_prox.c
    ${AKN_COMPONENTS}/akn_lf/lf_demod.c ${AKN_COMPONENTS}/akn_onewire/onewire.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake/fake_onewire.c)
# AKN-1106: the LF read file's lines, names and checksum.
set(LF_SRC_lf_log ${AKN_COMPONENTS}/akn_lf/lf_log.c ${AKN_COMPONENTS}/akn_onewire/onewire.c)
foreach(lf_test em4100 hid_prox lf_mod lf_session lf_log)
    add_executable(run_${lf_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${lf_test}.c
        ${LF_SRC_${lf_test}})
    target_include_directories(run_${lf_test}_tests PRIVATE ${LF_INCLUDES})
    target_compile_options(run_${lf_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${lf_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${lf_test}_tests PRIVATE unity)
    add_test(NAME akn_${lf_test}_tests COMMAND run_${lf_test}_tests)
endforeach()

# akn_onewire's pure 1-Wire core (AKN-1103, ADR-0034) over the modelled bus
# test/fake/fake_onewire.c, against scripts/gen_onewire_vectors.py.
add_executable(run_onewire_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_onewire.c
    ${AKN_COMPONENTS}/akn_onewire/onewire.c ${CMAKE_CURRENT_SOURCE_DIR}/../fake/fake_onewire.c)
target_include_directories(run_onewire_tests PRIVATE ${AKN_COMPONENTS}/akn_onewire/include
    ${AKN_COMPONENTS}/akn_err/include ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
target_compile_options(run_onewire_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_onewire_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_onewire_tests PRIVATE unity)
add_test(NAME akn_onewire_tests COMMAND run_onewire_tests)

# akn_hid's pure USB-HID core (AKN-1201/1202, ADR-0036): the US key map, boot-keyboard
# reports, the akn-hid v1 parser, the output policy and the runner (AKN-1203), against
# scripts/gen_hid_vectors.py.
set(HID_INCLUDES ${AKN_COMPONENTS}/akn_hid/include ${AKN_COMPONENTS}/akn_err/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
set(HID_SRC_hid_keymap ${AKN_COMPONENTS}/akn_hid/hid_keymap.c
    ${AKN_COMPONENTS}/akn_hid/hid_report.c)
set(HID_SRC_hid_script ${AKN_COMPONENTS}/akn_hid/hid_script.c
    ${AKN_COMPONENTS}/akn_hid/hid_policy.c ${AKN_COMPONENTS}/akn_hid/hid_keymap.c)
set(HID_SRC_hid_run ${AKN_COMPONENTS}/akn_hid/hid_run.c ${HID_SRC_hid_script}
    ${AKN_COMPONENTS}/akn_hid/hid_report.c)
set(HID_SRC_hid_session ${AKN_COMPONENTS}/akn_hid/hid_session.c
    ${AKN_COMPONENTS}/akn_hid/hid_log.c ${HID_SRC_hid_run})
set(HID_SRC_hid_record ${AKN_COMPONENTS}/akn_hid/hid_record.c ${HID_SRC_hid_session})
foreach(hid_test hid_keymap hid_script hid_run hid_session hid_record)
    add_executable(run_${hid_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${hid_test}.c
        ${HID_SRC_${hid_test}})
    target_include_directories(run_${hid_test}_tests PRIVATE ${HID_INCLUDES})
    target_compile_options(run_${hid_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${hid_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${hid_test}_tests PRIVATE unity)
    add_test(NAME akn_${hid_test}_tests COMMAND run_${hid_test}_tests)
endforeach()

# akn_power's idle policy (AKN-1301, ADR-0038).
add_executable(run_power_idle_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_power_idle.c
    ${AKN_COMPONENTS}/akn_power/power_idle.c)
target_include_directories(run_power_idle_tests PRIVATE ${AKN_COMPONENTS}/akn_power/include)
target_compile_options(run_power_idle_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_power_idle_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_power_idle_tests PRIVATE unity)
add_test(NAME akn_power_idle_tests COMMAND run_power_idle_tests)

# akn_fwupdate's pure core (AKN-1502, ADR-0040): the SHA-256, the staged image's verifier and
# the update state machine; AKN-1503: verify-then-write (fw_apply.c). akn_err.c is not needed.
set(FW_INCLUDES ${AKN_COMPONENTS}/akn_fwupdate/include)
set(FW_SRC_fw_sha256 ${AKN_COMPONENTS}/akn_fwupdate/fw_sha256.c)
set(FW_SRC_fw_image ${AKN_COMPONENTS}/akn_fwupdate/fw_image.c ${FW_SRC_fw_sha256})
set(FW_SRC_fw_update ${AKN_COMPONENTS}/akn_fwupdate/fw_update.c ${FW_SRC_fw_image})
set(FW_SRC_fw_apply ${AKN_COMPONENTS}/akn_fwupdate/fw_apply.c ${FW_SRC_fw_image})
foreach(fw_test fw_sha256 fw_image fw_update fw_apply)
    add_executable(run_${fw_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${fw_test}.c
        ${FW_SRC_${fw_test}})
    target_include_directories(run_${fw_test}_tests PRIVATE ${FW_INCLUDES})
    target_compile_options(run_${fw_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${fw_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${fw_test}_tests PRIVATE unity)
    add_test(NAME akn_${fw_test}_tests COMMAND run_${fw_test}_tests)
endforeach()

# akn_ble's pure advertising-PDU dissector (AKN-1002, ADR-0027) against
# spec-derived vectors. Only the pure core; akn_err.c is not needed (enum only).
set(BLE_INCLUDES ${AKN_COMPONENTS}/akn_ble/include)
set(BLE_SRC_ble_adv ${AKN_COMPONENTS}/akn_ble/ble_adv.c)
set(BLE_SRC_ble_svc ${AKN_COMPONENTS}/akn_ble/ble_svc.c ${AKN_COMPONENTS}/akn_ble/ble_adv.c)
foreach(ble_test ble_adv ble_svc)
    add_executable(run_${ble_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${ble_test}.c
        ${BLE_SRC_${ble_test}})
    target_include_directories(run_${ble_test}_tests PRIVATE ${BLE_INCLUDES})
    target_compile_options(run_${ble_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${ble_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${ble_test}_tests PRIVATE unity)
    add_test(NAME akn_${ble_test}_tests COMMAND run_${ble_test}_tests)
endforeach()

# akn_wifi_attack's pure management-frame builder (AKN-0001) and pure
# deauth/disassoc controller (AKN-0006, ADR-0057) against spec-derived
# vectors. Only the pure cores; akn_err.c comes from the global include dir.
set(WAT_INCLUDES ${AKN_COMPONENTS}/akn_wifi_attack/include)
set(WAT_SRC_dot11_mgmt ${AKN_COMPONENTS}/akn_wifi_attack/dot11_mgmt.c)
set(WAT_SRC_deauth_ctrl ${AKN_COMPONENTS}/akn_wifi_attack/deauth_ctrl.c
    ${AKN_COMPONENTS}/akn_wifi_attack/dot11_mgmt.c)
set(WAT_SRC_flood_ctrl ${AKN_COMPONENTS}/akn_wifi_attack/flood_ctrl.c
    ${AKN_COMPONENTS}/akn_wifi_attack/dot11_mgmt.c)
set(WAT_SRC_portal_core ${AKN_COMPONENTS}/akn_wifi_attack/portal_core.c)
set(WAT_SRC_captive_dns_core ${AKN_COMPONENTS}/akn_wifi_attack/captive_dns_core.c)
set(WAT_SRC_portal_ctrl ${AKN_COMPONENTS}/akn_wifi_attack/portal_ctrl.c)
set(WAT_SRC_trigger_ctrl ${AKN_COMPONENTS}/akn_wifi_attack/trigger_ctrl.c
    ${AKN_COMPONENTS}/akn_wifi_attack/deauth_ctrl.c
    ${AKN_COMPONENTS}/akn_wifi_attack/dot11_mgmt.c)
set(WAT_SRC_wps_core ${AKN_COMPONENTS}/akn_wifi_attack/wps_core.c)
set(WAT_SRC_wps_pin ${AKN_COMPONENTS}/akn_wifi_attack/wps_pin.c)
foreach(wat_test dot11_mgmt deauth_ctrl flood_ctrl portal_core captive_dns_core portal_ctrl
                  trigger_ctrl wps_core wps_pin)
    add_executable(run_${wat_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${wat_test}.c
        ${WAT_SRC_${wat_test}})
    target_include_directories(run_${wat_test}_tests PRIVATE ${WAT_INCLUDES})
    target_compile_options(run_${wat_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${wat_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${wat_test}_tests PRIVATE unity)
    add_test(NAME akn_wat_${wat_test}_tests COMMAND run_${wat_test}_tests)
endforeach()

# AKN-0028 (ADR-0081): pure WPS on-air engine — crypto primitives, DH group 5,
# frame codec and bounded state machine (host-only, no ESP-IDF).
add_executable(run_wps_crypto_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_wps_crypto.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_crypto.c)
target_include_directories(run_wps_crypto_tests PRIVATE ${WAT_INCLUDES})
target_compile_options(run_wps_crypto_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_wps_crypto_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_wps_crypto_tests PRIVATE unity)
add_test(NAME akn_wps_crypto_tests COMMAND run_wps_crypto_tests)

add_executable(run_wps_dh_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_wps_dh.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_dh.c)
target_include_directories(run_wps_dh_tests PRIVATE ${WAT_INCLUDES})
target_compile_options(run_wps_dh_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_wps_dh_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_wps_dh_tests PRIVATE unity)
add_test(NAME akn_wps_dh_tests COMMAND run_wps_dh_tests)

add_executable(run_wps_air_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_wps_air_core.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_air_core.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_core.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_crypto.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_dh.c)
target_include_directories(run_wps_air_core_tests PRIVATE ${WAT_INCLUDES})
target_compile_options(run_wps_air_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_wps_air_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_wps_air_core_tests PRIVATE unity)
add_test(NAME akn_wps_air_core_tests COMMAND run_wps_air_core_tests)

add_executable(run_wps_air_sm_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_wps_air_sm.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_air_core.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_air_sm.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_core.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_crypto.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_dh.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_pin.c)
target_include_directories(run_wps_air_sm_tests PRIVATE ${WAT_INCLUDES})
target_compile_options(run_wps_air_sm_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_wps_air_sm_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_wps_air_sm_tests PRIVATE unity)
add_test(NAME akn_wps_air_sm_tests COMMAND run_wps_air_sm_tests)

# akn_wifi's pure EAPOL/PMKID parser and hashcat-22000 writer (AKN-0009,
# ADR-0060) against spec-derived vectors; the parser's survey lookup links the
# survey core it reads.
set(WIFI_CORE_INCLUDES ${AKN_COMPONENTS}/akn_wifi/include)
add_executable(run_eapol_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_eapol_core.c
    ${AKN_COMPONENTS}/akn_wifi/eapol_core.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
)
target_include_directories(run_eapol_core_tests PRIVATE ${WIFI_CORE_INCLUDES})
target_compile_options(run_eapol_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_eapol_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_eapol_core_tests PRIVATE unity)
add_test(NAME akn_eapol_core_tests COMMAND run_eapol_core_tests)

add_executable(run_wpa22000_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_wpa22000.c
    ${AKN_COMPONENTS}/akn_wifi/wpa22000.c
)
target_include_directories(run_wpa22000_tests PRIVATE ${WIFI_CORE_INCLUDES})
target_compile_options(run_wpa22000_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_wpa22000_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_wpa22000_tests PRIVATE unity)
add_test(NAME akn_wpa22000_tests COMMAND run_wpa22000_tests)

# akn_ble_attack's pure BLE advertising builders and policy/arbiter (AKN-0010,
# ADR-0053). The builder suite also links akn_ble's receive dissector to
# round-trip composed payloads through ble_adv_parse.
set(BBA_INCLUDES ${AKN_COMPONENTS}/akn_ble_attack/include)
set(BBA_SRC_ble_adv_build ${AKN_COMPONENTS}/akn_ble_attack/adv_build.c
    ${AKN_COMPONENTS}/akn_ble/ble_adv.c)
set(BBA_SRC_ble_adv_policy ${AKN_COMPONENTS}/akn_ble_attack/adv_policy.c)
foreach(bba_test ble_adv_build ble_adv_policy)
    add_executable(run_${bba_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${bba_test}.c
        ${BBA_SRC_${bba_test}})
    target_include_directories(run_${bba_test}_tests PRIVATE ${BBA_INCLUDES}
        ${AKN_COMPONENTS}/akn_ble/include)
    target_compile_options(run_${bba_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${bba_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${bba_test}_tests PRIVATE unity)
    add_test(NAME akn_${bba_test}_tests COMMAND run_${bba_test}_tests)
endforeach()

# storage_core.c is linked only for akn_storage_state_str(); this copy is
# built without coverage so the state machine's own suite owns its figure.
add_library(storage_core_nocov OBJECT ${AKN_COMPONENTS}/akn_storage/storage_core.c)
target_include_directories(storage_core_nocov PRIVATE ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(storage_core_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})
add_library(storage_path_nocov OBJECT ${AKN_COMPONENTS}/akn_storage/storage_path.c)
target_include_directories(storage_path_nocov PRIVATE ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(storage_path_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})
# akn_storage's paths (pure) and file helpers (AKN-0203): the real POSIX
# I/O ops in a temp directory, and a fault-injecting wrapper around them.
add_executable(run_storage_path_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_storage_path.c
    ${AKN_COMPONENTS}/akn_storage/storage_path.c
)
target_include_directories(run_storage_path_tests PRIVATE ${AKN_COMPONENTS}/akn_storage
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(run_storage_path_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_storage_path_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_storage_path_tests PRIVATE unity)

add_executable(run_storage_file_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_storage_file.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/fault_io.c
    ${AKN_COMPONENTS}/akn_storage/storage_file.c
    ${AKN_COMPONENTS}/akn_storage/storage_io_posix.c
    $<TARGET_OBJECTS:storage_path_nocov>
)
target_include_directories(run_storage_file_tests PRIVATE ${AKN_COMPONENTS}/akn_storage
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(run_storage_file_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_storage_file_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_storage_file_tests PRIVATE unity)

add_library(storage_file_nocov OBJECT ${AKN_COMPONENTS}/akn_storage/storage_file.c
    ${AKN_COMPONENTS}/akn_storage/storage_io_posix.c ${AKN_COMPONENTS}/akn_storage/log_rotate.c)
target_include_directories(storage_file_nocov PRIVATE ${AKN_COMPONENTS}/akn_storage
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(storage_file_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})
add_executable(run_storage_log_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_storage_log.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/fault_io.c
    ${AKN_COMPONENTS}/akn_storage/storage_log.c
    $<TARGET_OBJECTS:storage_file_nocov>
    $<TARGET_OBJECTS:storage_path_nocov>
)
target_include_directories(run_storage_log_tests PRIVATE ${AKN_COMPONENTS}/akn_storage
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(run_storage_log_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_storage_log_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_storage_log_tests PRIVATE unity)

# The Storage app's pure file-manager rules (AKN-0018): sorting, names,
# size/space formatting, export naming and text-preview rules.
add_executable(run_storage_files_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_storage_files_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_storage/storage_files_core.c
)
target_include_directories(run_storage_files_core_tests PRIVATE
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include
    ${AKN_COMPONENTS}/akn_err/include ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_storage)
target_compile_options(run_storage_files_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_storage_files_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_storage_files_core_tests PRIVATE unity)
add_test(NAME akn_storage_files_core_tests COMMAND run_storage_files_core_tests)

# Crypto app pure vectors (AKN-0018): SHA-256/SHA-512/MD5, Base64, HEX/ASCII
# and the result view model.
add_executable(run_crypto_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_crypto_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_crypto/crypto_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_crypto/crypto_views.c
)
target_include_directories(run_crypto_core_tests PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_crypto ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_crypto_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_crypto_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_crypto_core_tests PRIVATE unity)
add_test(NAME akn_crypto_core_tests COMMAND run_crypto_core_tests)

add_executable(run_ui_storage_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_storage.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_storage/app_storage.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_storage/storage_wtest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_storage/storage_files.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_storage/storage_files_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../main/storage_ui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    $<TARGET_OBJECTS:storage_core_nocov>
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_storage_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../main ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_storage)
target_compile_options(run_ui_storage_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_storage_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_storage_tests PRIVATE unity)

# NDEF and tag names for apps on the UI port, without coverage (the core suites
# own that figure).
add_library(nfc_core_nocov OBJECT ${AKN_COMPONENTS}/akn_nfc/ndef.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_ident.c ${AKN_COMPONENTS}/akn_nfc/nfc_dump.c
    ${AKN_COMPONENTS}/akn_nfc/rc522.c ${AKN_COMPONENTS}/akn_nfc/mifare.c)
target_include_directories(nfc_core_nocov PRIVATE ${AKN_COMPONENTS}/akn_nfc
    ${AKN_COMPONENTS}/akn_nfc/include)
target_compile_options(nfc_core_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})

# The module descriptor (AKN-0501, ADR-0021) and the test-only fake 24C02.
set(FAKE_24C02 ${CMAKE_CURRENT_SOURCE_DIR}/../fake/fake_24c02.c)
set(MODULE_INCLUDES ${AKN_COMPONENTS}/akn_module ${AKN_COMPONENTS}/akn_module/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
foreach(mod_test module_desc fake_24c02 module_core module_claim)
    add_executable(run_${mod_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${mod_test}.c
        ${AKN_COMPONENTS}/akn_module/module_desc.c
        ${AKN_COMPONENTS}/akn_module/module_core.c ${FAKE_24C02})
    target_include_directories(run_${mod_test}_tests PRIVATE ${MODULE_INCLUDES})
    target_compile_options(run_${mod_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${mod_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${mod_test}_tests PRIVATE unity)
    add_test(NAME akn_${mod_test}_tests COMMAND run_${mod_test}_tests)
endforeach()

# akn_subghz's pure cores (AKN-0601, ADR-0022): the register profiles, the CC1101
# driver and the module service, against the test-only fake CC1101 (shared with the
# emulator test image) and, for the service, the real module core over the fake 24C02.
set(SUBGHZ_CORE_SOURCES
    ${AKN_COMPONENTS}/akn_subghz/cc1101_regs.c
    ${AKN_COMPONENTS}/akn_subghz/cc1101_drv.c
    ${AKN_COMPONENTS}/akn_subghz/subghz_rssi.c
    ${AKN_COMPONENTS}/akn_subghz/subghz_raw.c
    ${AKN_COMPONENTS}/akn_subghz/subghz_decode.c
    ${AKN_COMPONENTS}/akn_subghz/subghz_txpolicy.c
    ${AKN_COMPONENTS}/akn_subghz/subghz_svc.c
)
set(FAKE_CC1101 ${CMAKE_CURRENT_SOURCE_DIR}/../fake/fake_cc1101.c)
set(SUBGHZ_INCLUDES ${AKN_COMPONENTS}/akn_subghz ${AKN_COMPONENTS}/akn_subghz/include
    ${AKN_COMPONENTS}/akn_subghz_transport/include ${MODULE_INCLUDES})
foreach(sg_test cc1101_regs cc1101_drv fake_cc1101 subghz_service subghz_rssi subghz_measure
        subghz_raw subghz_capture subghz_decode subghz_txpolicy subghz_tx)
    add_executable(run_${sg_test}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${sg_test}.c
        ${SUBGHZ_CORE_SOURCES} ${FAKE_CC1101}
        ${AKN_COMPONENTS}/akn_module/module_desc.c
        ${AKN_COMPONENTS}/akn_module/module_core.c ${FAKE_24C02})
    target_include_directories(run_${sg_test}_tests PRIVATE ${SUBGHZ_INCLUDES})
    target_compile_options(run_${sg_test}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${sg_test}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${sg_test}_tests PRIVATE unity)
    add_test(NAME akn_${sg_test}_tests COMMAND run_${sg_test}_tests)
endforeach()

# The lab's pin safety (AKN-0701, ADR-0023): the board's pin classes, the test-only pad model,
# the pure pad decisions over the real module core and fake 24C02, and the production transport
# over the fake HAL.
set(FAKE_LAB ${CMAKE_CURRENT_SOURCE_DIR}/../fake/fake_lab.c)
set(LAB_INCLUDES ${AKN_COMPONENTS}/akn_lab ${AKN_COMPONENTS}/akn_lab/include
    ${AKN_COMPONENTS}/akn_lab_transport/include ${MODULE_INCLUDES})
add_executable(run_board_pins_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_board_pins.c
    ${AKN_COMPONENTS}/akn_err/akn_err.c ${AKN_COMPONENTS}/akn_board/akn_board.c)
target_compile_options(run_board_pins_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_board_pins_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_board_pins_tests PRIVATE unity)
add_test(NAME akn_board_pins_tests COMMAND run_board_pins_tests)

add_executable(run_fake_lab_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_fake_lab.c ${FAKE_LAB}
    ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_fake_lab_tests PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
target_compile_options(run_fake_lab_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_fake_lab_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_fake_lab_tests PRIVATE unity)
add_test(NAME akn_fake_lab_tests COMMAND run_fake_lab_tests)

add_executable(run_lab_pins_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_pins.c
    ${AKN_COMPONENTS}/akn_lab/lab_pins.c ${AKN_COMPONENTS}/akn_lab/lab_pwm.c
    ${AKN_COMPONENTS}/akn_lab/lab_meas.c
    ${FAKE_LAB} ${FAKE_24C02}
    ${AKN_COMPONENTS}/akn_err/akn_err.c ${AKN_COMPONENTS}/akn_board/akn_board.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/akn_board_host.c
    ${AKN_COMPONENTS}/akn_module/module_desc.c ${AKN_COMPONENTS}/akn_module/module_core.c)
target_include_directories(run_lab_pins_tests PRIVATE ${LAB_INCLUDES})
target_compile_options(run_lab_pins_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_pins_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_pins_tests PRIVATE unity)
add_test(NAME akn_lab_pins_tests COMMAND run_lab_pins_tests)

# The frequency and duty arithmetic (AKN-0703, ADR-0023 §4) against the edge sets of
# scripts/gen_lab_vectors.py, an independent Python implementation.
add_executable(run_lab_meas_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_meas.c
    ${AKN_COMPONENTS}/akn_lab/lab_meas.c)
target_include_directories(run_lab_meas_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
target_compile_options(run_lab_meas_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_meas_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_meas_tests PRIVATE unity)
add_test(NAME akn_lab_meas_tests COMMAND run_lab_meas_tests)

add_executable(run_lab_pwm_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_pwm.c
    ${AKN_COMPONENTS}/akn_lab/lab_pwm.c)
target_include_directories(run_lab_pwm_tests PRIVATE ${LAB_INCLUDES})
target_compile_options(run_lab_pwm_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_pwm_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_pwm_tests PRIVATE unity)
add_test(NAME akn_lab_pwm_tests COMMAND run_lab_pwm_tests)

add_executable(run_lab_service_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_service.c
    ${AKN_COMPONENTS}/akn_lab_transport/lab_transport_hal.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/akn_hal_host.c
    ${AKN_COMPONENTS}/akn_err/akn_err.c ${AKN_COMPONENTS}/akn_board/akn_board.c)
target_include_directories(run_lab_service_tests PRIVATE ${LAB_INCLUDES})
target_compile_options(run_lab_service_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_service_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_service_tests PRIVATE unity)
add_test(NAME akn_lab_service_tests COMMAND run_lab_service_tests)

# The I2C scanner's rules (AKN-0704, ADR-0023 §5): lab_i2c.c and the hints over the test-only bus,
# behind the host shim of the transport's I2C group (the production header's guard), against the
# vectors of scripts/gen_lab_vectors.py.
add_executable(run_lab_i2c_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_i2c.c
    ${AKN_COMPONENTS}/akn_lab/lab_i2c.c ${AKN_COMPONENTS}/akn_lab/lab_i2c_hints.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/lab_transport_i2c_host.c
    ${FAKE_LAB} ${FAKE_24C02} ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_lab_i2c_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
target_compile_options(run_lab_i2c_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_i2c_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_i2c_tests PRIVATE unity)
add_test(NAME akn_lab_i2c_tests COMMAND run_lab_i2c_tests)

# The UART tool (AKN-0705, ADR-0023 §7): its data rules and auto-baud against the vectors of
# scripts/gen_lab_vectors.py, and the session over the host shim of the transport's UART group and
# the test-only peer, with the real pin hold of lab_pins.c.
add_executable(run_lab_uart_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_uart.c
    ${AKN_COMPONENTS}/akn_lab/lab_uart.c ${FAKE_LAB} ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_lab_uart_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
target_compile_options(run_lab_uart_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_uart_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_uart_tests PRIVATE unity)
add_test(NAME akn_lab_uart_tests COMMAND run_lab_uart_tests)

add_executable(run_lab_autobaud_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_autobaud.c
    ${AKN_COMPONENTS}/akn_lab/lab_autobaud.c ${AKN_COMPONENTS}/akn_lab/lab_uart.c
    ${FAKE_LAB} ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_lab_autobaud_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
target_compile_options(run_lab_autobaud_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_autobaud_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_autobaud_tests PRIVATE unity)
add_test(NAME akn_lab_autobaud_tests COMMAND run_lab_autobaud_tests)

add_executable(run_lab_uart_svc_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_uart_svc.c
    ${AKN_COMPONENTS}/akn_lab/lab_uart_svc.c ${AKN_COMPONENTS}/akn_lab/lab_uart.c
    ${AKN_COMPONENTS}/akn_lab/lab_autobaud.c ${AKN_COMPONENTS}/akn_lab/lab_pins.c
    ${AKN_COMPONENTS}/akn_lab/lab_pwm.c ${AKN_COMPONENTS}/akn_lab/lab_meas.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/lab_transport_uart_host.c ${FAKE_LAB}
    ${AKN_COMPONENTS}/akn_err/akn_err.c ${AKN_COMPONENTS}/akn_board/akn_board.c)
target_include_directories(run_lab_uart_svc_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
target_compile_options(run_lab_uart_svc_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_uart_svc_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_uart_svc_tests PRIVATE unity)
add_test(NAME akn_lab_uart_svc_tests COMMAND run_lab_uart_svc_tests)

# The UART app (AKN-0705, ADR-0023 §7): its pure rows and texts, its card log over an in-memory
# akn_storage, and the real app on the UI port over the real session, the pin hold and the test-only
# peer.
add_executable(run_uart_views_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_uart_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_uart/uart_views.c
    ${AKN_COMPONENTS}/akn_lab/lab_uart.c ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_uart_views_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_uart)
target_compile_options(run_uart_views_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_uart_views_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_uart_views_tests PRIVATE unity)
add_test(NAME akn_uart_views_tests COMMAND run_uart_views_tests)

add_executable(run_uart_log_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_uart_log.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_uart/uart_log.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/storage_fake.c
    ${AKN_COMPONENTS}/akn_lab/lab_uart.c ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_uart_log_tests BEFORE PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}/port/include ${AKN_COMPONENTS}/akn_log/include ${LAB_INCLUDES}
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_uart)
target_compile_options(run_uart_log_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_uart_log_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_uart_log_tests PRIVATE unity)
add_test(NAME akn_uart_log_tests COMMAND run_uart_log_tests)

add_executable(run_ui_uart_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_uart.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_uart/app_uart.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_uart/uart_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_uart/uart_log.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_uart.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/lab_transport_uart_host.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/storage_fake.c
    ${AKN_COMPONENTS}/akn_lab/lab_uart.c
    ${AKN_COMPONENTS}/akn_lab/lab_autobaud.c
    ${AKN_COMPONENTS}/akn_lab/lab_uart_svc.c
    ${AKN_COMPONENTS}/akn_lab/lab_pins.c
    ${AKN_COMPONENTS}/akn_lab/lab_pwm.c
    ${AKN_COMPONENTS}/akn_lab/lab_meas.c
    ${AKN_COMPONENTS}/akn_board/akn_board.c
    ${FAKE_LAB}
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_uart_tests BEFORE PRIVATE ${UI_PORT_INCLUDES} ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_uart
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include)
target_compile_options(run_ui_uart_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_uart_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_uart_tests PRIVATE unity)
add_test(NAME akn_ui_uart_tests COMMAND run_ui_uart_tests)

# The SPI probe (AKN-0706, ADR-0023 §6): its rules over the real module core and fake 24C02, the
# host shim of the transport's SPI group (the production header's guard), the test-only SPI devices
# and the fake CC1101 (which must see nothing), against the vectors of scripts/gen_lab_vectors.py.
add_executable(run_lab_spi_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_lab_spi.c
    ${AKN_COMPONENTS}/akn_lab/lab_spi.c ${AKN_COMPONENTS}/akn_lab/lab_i2c.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/lab_transport_spi_host.c
    ${AKN_COMPONENTS}/akn_module/module_desc.c ${AKN_COMPONENTS}/akn_module/module_core.c
    ${FAKE_LAB} ${FAKE_24C02} ${FAKE_CC1101} ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_lab_spi_tests PRIVATE ${LAB_INCLUDES}
    ${AKN_COMPONENTS}/akn_subghz_transport/include ${CMAKE_CURRENT_SOURCE_DIR}/../fake)
target_compile_options(run_lab_spi_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_lab_spi_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_lab_spi_tests PRIVATE unity)
add_test(NAME akn_lab_spi_tests COMMAND run_lab_spi_tests)

# The I2C app (AKN-0704, ADR-0023 §5): its pure editor rows on their own.
add_executable(run_i2c_views_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_i2c_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_i2c/i2c_views.c
    ${AKN_COMPONENTS}/akn_lab/lab_i2c.c ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_i2c_views_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_i2c)
target_compile_options(run_i2c_views_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_i2c_views_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_i2c_views_tests PRIVATE unity)
add_test(NAME akn_i2c_views_tests COMMAND run_i2c_views_tests)

# The real I2C app on the UI port (AKN-0704) over the real rules, the transport guard and the
# test-only bus.
add_executable(run_ui_i2c_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_i2c.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_i2c/app_i2c.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_i2c/i2c_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_i2c.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/lab_transport_i2c_host.c
    ${AKN_COMPONENTS}/akn_lab/lab_i2c.c
    ${AKN_COMPONENTS}/akn_lab/lab_i2c_hints.c
    ${FAKE_LAB} ${FAKE_24C02}
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_i2c_tests BEFORE PRIVATE ${UI_PORT_INCLUDES} ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_i2c)
target_compile_options(run_ui_i2c_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_i2c_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_i2c_tests PRIVATE unity)
add_test(NAME akn_ui_i2c_tests COMMAND run_ui_i2c_tests)

# The SPI app (AKN-0706, ADR-0023 §6): its pure setup rows on their own, and the real app on the
# UI port over the real rules, the real module core, the transport guard and the test-only devices.
add_executable(run_spi_views_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_spi_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_spi/spi_views.c
    ${AKN_COMPONENTS}/akn_lab/lab_spi.c ${AKN_COMPONENTS}/akn_lab/lab_i2c.c
    ${AKN_COMPONENTS}/akn_err/akn_err.c)
target_include_directories(run_spi_views_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_spi)
target_compile_options(run_spi_views_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_spi_views_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_spi_views_tests PRIVATE unity)
add_test(NAME akn_spi_views_tests COMMAND run_spi_views_tests)

add_executable(run_ui_spi_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_spi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_spi/app_spi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_spi/spi_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_spi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/lab_transport_spi_host.c
    ${AKN_COMPONENTS}/akn_lab/lab_spi.c
    ${AKN_COMPONENTS}/akn_lab/lab_i2c.c
    ${AKN_COMPONENTS}/akn_module/module_desc.c
    ${AKN_COMPONENTS}/akn_module/module_core.c
    ${FAKE_LAB} ${FAKE_24C02}
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_spi_tests BEFORE PRIVATE ${UI_PORT_INCLUDES} ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_spi)
target_compile_options(run_ui_spi_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_spi_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_spi_tests PRIVATE unity)
add_test(NAME akn_ui_spi_tests COMMAND run_ui_spi_tests)

# The real NFC app on the UI port (AKN-0404) with a fake akn_nfc.
add_executable(run_ui_nfc_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_nfc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_nfc/app_nfc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_nfc/nfc_view.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_nfc/nfc_write.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_nfc/nfc_save.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_nfc/nfc_mifare.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_nfc.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    $<TARGET_OBJECTS:nfc_core_nocov>
    $<TARGET_OBJECTS:storage_core_nocov>
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_nfc_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_nfc ${AKN_COMPONENTS}/akn_nfc/include ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_nfc)
target_compile_options(run_ui_nfc_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_nfc_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_nfc_tests PRIVATE unity)

# The real Sub-GHz app on the UI port (AKN-0602/0603) with a fake akn_subghz and the
# in-memory card. The pure RSSI and raw-capture helpers are linked without coverage
# (test_subghz_rssi and test_subghz_raw own those figures).
add_library(subghz_rssi_nocov OBJECT ${AKN_COMPONENTS}/akn_subghz/subghz_rssi.c)
target_include_directories(subghz_rssi_nocov PRIVATE ${AKN_COMPONENTS}/akn_subghz/include
    ${AKN_COMPONENTS}/akn_subghz_transport/include ${MODULE_INCLUDES})
target_compile_options(subghz_rssi_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})
add_library(subghz_raw_nocov OBJECT ${AKN_COMPONENTS}/akn_subghz/subghz_raw.c)
target_include_directories(subghz_raw_nocov PRIVATE ${AKN_COMPONENTS}/akn_subghz/include
    ${AKN_COMPONENTS}/akn_subghz_transport/include ${MODULE_INCLUDES})
target_compile_options(subghz_raw_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})
add_library(subghz_decode_nocov OBJECT ${AKN_COMPONENTS}/akn_subghz/subghz_decode.c)
target_include_directories(subghz_decode_nocov PRIVATE ${AKN_COMPONENTS}/akn_subghz/include
    ${AKN_COMPONENTS}/akn_subghz_transport/include ${MODULE_INCLUDES})
target_compile_options(subghz_decode_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})
add_library(subghz_txpolicy_nocov OBJECT ${AKN_COMPONENTS}/akn_subghz/subghz_txpolicy.c)
target_include_directories(subghz_txpolicy_nocov PRIVATE ${AKN_COMPONENTS}/akn_subghz/include
    ${AKN_COMPONENTS}/akn_subghz_transport/include ${MODULE_INCLUDES})
target_compile_options(subghz_txpolicy_nocov PRIVATE ${OUR_WARNING_FLAGS} ${OUR_SANITIZER_FLAGS})
add_executable(run_ui_subghz_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_subghz.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_subghz/app_subghz.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_subghz/subghz_view.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_subghz/subghz_files.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_subghz/subghz_send.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_subghz.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    $<TARGET_OBJECTS:subghz_rssi_nocov>
    $<TARGET_OBJECTS:subghz_raw_nocov>
    $<TARGET_OBJECTS:subghz_decode_nocov>
    $<TARGET_OBJECTS:subghz_txpolicy_nocov>
    $<TARGET_OBJECTS:storage_core_nocov>
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_subghz_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_subghz/include ${AKN_COMPONENTS}/akn_subghz_transport/include
    ${MODULE_INCLUDES} ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_subghz)
target_compile_options(run_ui_subghz_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_subghz_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_subghz_tests PRIVATE unity)

# The real IR app on the UI port (AKN-0305/0306) with fake akn_ir / akn_storage.
add_executable(run_ui_ir_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_ir.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ir/app_ir.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ir/ir_save.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ir/ir_browse.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ir/ir_view.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ir/ir_detail.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ir/ir_edit.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ir/ir_send.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_ir.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    $<TARGET_OBJECTS:ir_core_nocov>
    $<TARGET_OBJECTS:storage_core_nocov>
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_ir_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ir)
target_compile_options(run_ui_ir_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_ir_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_ir_tests PRIVATE unity)

# The real Diagnostics screen on the UI port, with a settable fake akn_diag.
add_executable(run_ui_diagnostics_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_diagnostics.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_diagnostics/app_diagnostics.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_diagnostics/sysmon_view.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_diag.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_diagnostics_tests BEFORE PRIVATE ${UI_PORT_INCLUDES})
target_compile_options(run_ui_diagnostics_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_diagnostics_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_diagnostics_tests PRIVATE unity)

# The self-test (AKN-0707, ADR-0023 section 8): the runner, the report formatter, the root's checks
# and export over a model of the machine (test/host/support/selftest_env_fake.c), the app's pure
# rows and walk, and the real app on the UI port over the real service.
set(SELFTEST_INCLUDES ${AKN_COMPONENTS}/akn_diag ${AKN_COMPONENTS}/akn_diag/include
    ${AKN_COMPONENTS}/akn_module/include ${AKN_COMPONENTS}/akn_settings
    ${AKN_COMPONENTS}/akn_settings/include ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include ${AKN_COMPONENTS}/akn_input/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../main ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_selftest)
set(SELFTEST_CORE ${AKN_COMPONENTS}/akn_diag/selftest_core.c)
set(SELFTEST_REPORT ${AKN_COMPONENTS}/akn_diag/selftest_report.c)
set(SELFTEST_ROOT ${CMAKE_CURRENT_SOURCE_DIR}/../../main)
set(SELFTEST_FAKE ${CMAKE_CURRENT_SOURCE_DIR}/support/selftest_env_fake.c
    ${AKN_COMPONENTS}/akn_settings/settings_core.c ${AKN_COMPONENTS}/akn_err/akn_err.c)
function(selftest_test name)
    add_executable(run_${name}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${name}.c ${ARGN})
    target_include_directories(run_${name}_tests PRIVATE ${SELFTEST_INCLUDES})
    target_compile_options(run_${name}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${name}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${name}_tests PRIVATE unity)
    add_test(NAME akn_${name}_tests COMMAND run_${name}_tests)
endfunction()
selftest_test(selftest_core ${SELFTEST_CORE})
selftest_test(selftest_report ${SELFTEST_REPORT} ${SELFTEST_CORE})
selftest_test(selftest_checks ${SELFTEST_ROOT}/selftest_checks.c ${SELFTEST_ROOT}/selftest_sha256.c
    ${SELFTEST_FAKE})
selftest_test(selftest_export ${SELFTEST_ROOT}/selftest_export.c ${SELFTEST_REPORT} ${SELFTEST_CORE}
    ${SELFTEST_FAKE})
selftest_test(selftest_views ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_selftest/selftest_views.c)

add_executable(run_ui_selftest_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_selftest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_selftest/app_selftest.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_selftest/selftest_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_selftest.c
    ${SELFTEST_CORE}
    ${AKN_COMPONENTS}/akn_diag/selftest_svc.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_selftest_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_diag ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_selftest)
target_compile_options(run_ui_selftest_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_selftest_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_selftest_tests PRIVATE unity)
add_test(NAME akn_ui_selftest_tests COMMAND run_ui_selftest_tests)

add_test(NAME akn_host_tests COMMAND run_tests)
add_test(NAME akn_board_tests COMMAND run_board_tests)
add_test(NAME akn_hal_tests COMMAND run_hal_tests)
add_test(NAME akn_event_tests COMMAND run_event_tests)
add_test(NAME akn_input_tests COMMAND run_input_tests)
add_test(NAME akn_input_sample_tests COMMAND run_input_sample_tests)
add_test(NAME akn_gfx_tests COMMAND run_gfx_tests)
add_test(NAME akn_text_tests COMMAND run_text_tests)
add_test(NAME akn_wrap_tests COMMAND run_wrap_tests)
add_test(NAME akn_display_band_tests COMMAND run_display_band_tests)
add_test(NAME akn_menu_model_tests COMMAND run_menu_model_tests)
add_test(NAME akn_ui_damage_tests COMMAND run_ui_damage_tests)
add_test(NAME akn_app_catalog_tests COMMAND run_app_catalog_tests)
add_test(NAME akn_ui_launcher_tests COMMAND run_ui_launcher_tests)
add_test(NAME akn_ui_narrow_launcher_tests COMMAND run_ui_narrow_launcher_tests)
add_test(NAME akn_ui_displaytest_tests COMMAND run_ui_displaytest_tests)
add_test(NAME akn_ui_apps_tests COMMAND run_ui_apps_tests)
add_test(NAME akn_dialog_layout_tests COMMAND run_dialog_layout_tests)
add_test(NAME akn_ui_dialog_tests COMMAND run_ui_dialog_tests)
add_test(NAME akn_ui_navigation_tests COMMAND run_ui_navigation_tests)
add_test(NAME akn_app_fault_tests COMMAND run_app_fault_tests)
add_test(NAME akn_ui_fault_tests COMMAND run_ui_fault_tests)
add_test(NAME akn_diag_core_tests COMMAND run_diag_core_tests)
# The automatic medium-selection policy (AKN-0002, ADR-0050): pure.
add_executable(run_medium_select_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_medium_select.c
    ${AKN_COMPONENTS}/akn_storage_medium/medium_select_core.c
)
target_include_directories(run_medium_select_tests PRIVATE
    ${AKN_COMPONENTS}/akn_storage_medium ${AKN_COMPONENTS}/akn_storage_medium/include
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_medium_select_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_medium_select_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_medium_select_tests PRIVATE unity)

add_test(NAME akn_storage_core_tests COMMAND run_storage_core_tests)
add_test(NAME akn_medium_select_tests COMMAND run_medium_select_tests)
add_test(NAME akn_settings_core_tests COMMAND run_settings_core_tests)
add_test(NAME akn_buzzer_volume_tests COMMAND run_buzzer_volume_tests)
add_test(NAME akn_storage_path_tests COMMAND run_storage_path_tests)
add_test(NAME akn_storage_file_tests COMMAND run_storage_file_tests)
add_test(NAME akn_storage_log_tests COMMAND run_storage_log_tests)
add_test(NAME akn_log_ring_tests COMMAND run_log_ring_tests)
add_test(NAME akn_log_rotate_tests COMMAND run_log_rotate_tests)
add_test(NAME akn_ui_storage_tests COMMAND run_ui_storage_tests)
add_test(NAME akn_ui_settings_tests COMMAND run_ui_settings_tests)
add_test(NAME akn_ui_ir_tests COMMAND run_ui_ir_tests)
add_test(NAME akn_ui_nfc_tests COMMAND run_ui_nfc_tests)
add_test(NAME akn_ui_subghz_tests COMMAND run_ui_subghz_tests)

# The GPIO app (AKN-0702, ADR-0023): its pure pin view on its own, and the real app on the UI
# port over the real pad decisions (lab_pins.c, lab_pwm.c) and the test-only pad model.
add_executable(run_gpio_views_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_gpio_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_gpio/gpio_views.c
    ${AKN_COMPONENTS}/akn_lab/lab_pwm.c)
target_include_directories(run_gpio_views_tests PRIVATE ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_gpio)
target_compile_options(run_gpio_views_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_gpio_views_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_gpio_views_tests PRIVATE unity)
add_test(NAME akn_gpio_views_tests COMMAND run_gpio_views_tests)

add_executable(run_ui_gpio_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_gpio.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_gpio/app_gpio.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_gpio/gpio_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_gpio.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_module.c
    ${CMAKE_CURRENT_SOURCE_DIR}/support/akn_board_host.c
    ${AKN_COMPONENTS}/akn_lab/lab_pins.c
    ${AKN_COMPONENTS}/akn_lab/lab_pwm.c
    ${AKN_COMPONENTS}/akn_lab/lab_meas.c
    ${AKN_COMPONENTS}/akn_board/akn_board.c
    ${FAKE_LAB}
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_gpio_tests BEFORE PRIVATE ${UI_PORT_INCLUDES} ${LAB_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../fake ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_gpio)
target_compile_options(run_ui_gpio_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_gpio_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_gpio_tests PRIVATE unity)
add_test(NAME akn_ui_gpio_tests COMMAND run_ui_gpio_tests)
add_test(NAME akn_ui_app_caps_tests COMMAND run_ui_app_caps_tests)
add_test(NAME akn_ui_modules_tests COMMAND run_ui_modules_tests)
add_test(NAME akn_ui_diagnostics_tests COMMAND run_ui_diagnostics_tests)
add_test(NAME akn_ui_format_tests COMMAND run_ui_format_tests)

# akn_net_toolkit pure cores (AKN-0016, ADR-0065): IPv4 subnet math, sweep
# and port-scan plans, DNS A/AAAA/PTR codec, connection and operation state
# machines, formatting and the `akn-net 1` report.
set(NET_TOOLKIT_INCLUDES ${AKN_COMPONENTS}/akn_net_toolkit/include)
set(NET_TOOLKIT_CORES
    ${AKN_COMPONENTS}/akn_net_toolkit/net_subnet.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_portscan.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_dns_codec.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_conn.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_op.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_fmt.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_report.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_http.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_tls_fmt.c)
add_executable(run_net_toolkit_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_net_toolkit.c
    ${NET_TOOLKIT_CORES}
    ${AKN_COMPONENTS}/akn_err/akn_err.c
)
target_include_directories(run_net_toolkit_tests PRIVATE ${NET_TOOLKIT_INCLUDES}
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_net_toolkit_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_net_toolkit_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_net_toolkit_tests PRIVATE unity)
add_test(NAME akn_net_toolkit_tests COMMAND run_net_toolkit_tests)

# akn_net_toolkit pure HTTP/TLS cores (AKN-0017, ADR-0066): URL/request
# build, response parsing/preview/chunked/fuzz bounds and TLS metadata
# formatting (subject/issuer/validity/SAN/key/summary/chain).
add_executable(run_net_http_tls_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_net_http_tls.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_http.c
    ${AKN_COMPONENTS}/akn_net_toolkit/net_tls_fmt.c
    ${AKN_COMPONENTS}/akn_err/akn_err.c
)
target_include_directories(run_net_http_tls_tests PRIVATE ${NET_TOOLKIT_INCLUDES}
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_net_http_tls_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_net_http_tls_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_net_http_tls_tests PRIVATE unity)
add_test(NAME akn_net_http_tls_tests COMMAND run_net_http_tls_tests)

# akn_net_attack pure cores (AKN-0022, ADR-0071): 802.11 data-frame
# build/parse with LLC/SNAP and QoS/HT offsets, ARP request/reply codec and
# the poison/restore/forward controller.
set(NET_ATTACK_INCLUDES ${AKN_COMPONENTS}/akn_net_attack/include)
add_executable(run_net_attack_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_net_attack.c
    ${AKN_COMPONENTS}/akn_net_attack/net_l2.c
    ${AKN_COMPONENTS}/akn_net_attack/net_arp.c
    ${AKN_COMPONENTS}/akn_err/akn_err.c
)
target_include_directories(run_net_attack_tests PRIVATE ${NET_ATTACK_INCLUDES}
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_net_attack_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_net_attack_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_net_attack_tests PRIVATE unity)
add_test(NAME akn_net_attack_tests COMMAND run_net_attack_tests)

# akn_net_attack pure IPv4/UDP, DNS-spoof and DHCP-starvation cores (AKN-0023,
# ADR-0072): header checksums, DNS query/response vectors and rules, ARP-spoof
# wrapper controller, DHCPDISCOVER fields, MAC uniqueness, rate/duration/stop.
add_executable(run_net_dns_dhcp_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_net_dns_dhcp.c
    ${AKN_COMPONENTS}/akn_net_attack/net_l2.c
    ${AKN_COMPONENTS}/akn_net_attack/net_arp.c
    ${AKN_COMPONENTS}/akn_net_attack/net_ip_udp.c
    ${AKN_COMPONENTS}/akn_net_attack/net_dns_spoof.c
    ${AKN_COMPONENTS}/akn_net_attack/net_dhcp_flood.c
    ${AKN_COMPONENTS}/akn_err/akn_err.c
)
target_include_directories(run_net_dns_dhcp_tests PRIVATE ${NET_ATTACK_INCLUDES}
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_net_dns_dhcp_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_net_dns_dhcp_tests PRIVATE ${OUR_SANITIZER_FLAGS}
    ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_net_dns_dhcp_tests PRIVATE unity)
add_test(NAME akn_net_dns_dhcp_tests COMMAND run_net_dns_dhcp_tests)

# The real Network Toolkit app on the host UI test port (AKN-0016): the fake
# lwIP/esp_wifi port drives connect/errors/ping/ARP/TCP/DNS/subnet and the
# in-memory card holds the saved report.
add_executable(run_ui_net_toolkit_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_net_toolkit.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_net_toolkit/app_net_toolkit.c
    ${NET_TOOLKIT_CORES}
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_net_toolkit.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    $<TARGET_OBJECTS:storage_core_nocov>
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_net_toolkit_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${NET_TOOLKIT_INCLUDES}
    ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_net_toolkit)
target_compile_options(run_ui_net_toolkit_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_net_toolkit_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_net_toolkit_tests PRIVATE unity)
add_test(NAME akn_ui_net_toolkit_tests COMMAND run_ui_net_toolkit_tests)

# The real Crypto app on the host UI test port (AKN-0018): tool list, input
# editor, SHA-256/512, MD5 (legacy), Base64, HEX/ASCII and random bytes with
# the deterministic platform-RNG fake.
add_executable(run_ui_crypto_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_crypto.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_crypto/app_crypto.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_crypto/crypto_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_crypto/crypto_views.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_crypto.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_crypto_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_crypto)
target_compile_options(run_ui_crypto_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_crypto_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_crypto_tests PRIVATE unity)
add_test(NAME akn_ui_crypto_tests COMMAND run_ui_crypto_tests)

# AKN-1602: the same screens on the breadboard kit's 240x240 panel. A narrow suite links what
# its 320-px suite links, with its own test file and the narrow checks in place of the first
# source (the 320-px suite's test file).
function(akn_narrow_ui_test name base)
    get_target_property(srcs ${base} SOURCES)
    list(REMOVE_AT srcs 0)
    get_target_property(incs ${base} INCLUDE_DIRECTORIES)
    add_executable(run_${name}_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_${name}.c
        ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c ${srcs})
    target_include_directories(run_${name}_tests PRIVATE ${incs})
    target_compile_options(run_${name}_tests PRIVATE ${OUR_C_FLAGS})
    target_link_options(run_${name}_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
    target_link_libraries(run_${name}_tests PRIVATE unity)
    add_test(NAME akn_${name}_tests COMMAND run_${name}_tests)
endfunction()
akn_narrow_ui_test(ui_narrow run_ui_apps_tests)
akn_narrow_ui_test(ui_narrow_i2c run_ui_i2c_tests)
akn_narrow_ui_test(ui_narrow_spi run_ui_spi_tests)
akn_narrow_ui_test(ui_narrow_gpio run_ui_gpio_tests)
akn_narrow_ui_test(ui_narrow_uart run_ui_uart_tests)
akn_narrow_ui_test(ui_narrow_selftest run_ui_selftest_tests)
akn_narrow_ui_test(ui_narrow_subghz run_ui_subghz_tests)
akn_narrow_ui_test(ui_narrow_nfc run_ui_nfc_tests)
akn_narrow_ui_test(ui_narrow_storage run_ui_storage_tests)
akn_narrow_ui_test(ui_narrow_modules run_ui_modules_tests)
akn_narrow_ui_test(ui_narrow_diagnostics run_ui_diagnostics_tests)
akn_narrow_ui_test(ui_narrow_settings run_ui_settings_tests)
akn_narrow_ui_test(ui_narrow_ir run_ui_ir_tests)
akn_narrow_ui_test(ui_narrow_net_toolkit run_ui_net_toolkit_tests)
akn_narrow_ui_test(ui_narrow_crypto run_ui_crypto_tests)

# The real Wi-Fi/BLE app on the 240x240 panel (AKN-0005): AP list, detail with
# security findings, history bars, BLE view and the survey save/read-back, with
# fake Wi-Fi/BLE services and the in-memory card.
add_executable(run_ui_wifi_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi/app_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi/wifi_files.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${AKN_COMPONENTS}/akn_wifi/capture_core.c
    ${AKN_COMPONENTS}/akn_wifi/history_core.c
    ${AKN_COMPONENTS}/akn_wifi/wifi_log.c
    ${AKN_COMPONENTS}/akn_ble/ble_svc.c
    ${AKN_COMPONENTS}/akn_ble/ble_adv.c
    $<TARGET_OBJECTS:storage_core_nocov>
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_wifi_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_wifi/include ${AKN_COMPONENTS}/akn_ble/include
    ${AKN_COMPONENTS}/akn_storage/include ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi)
target_compile_options(run_ui_wifi_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_wifi_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_wifi_tests PRIVATE unity)
add_test(NAME akn_ui_wifi_tests COMMAND run_ui_wifi_tests)

# The real Wi-Fi Deauth/Dissoc app on the 240x240 panel (AKN-0006, ADR-0057):
# target list from the survey, setup options, explicit confirmation, running
# counters/mode, stop/error/duration paths and app exit, with fake Wi-Fi
# service, attack port and tick source.
add_executable(run_ui_wifi_attack_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_wifi_attack.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_attack/app_wifi_attack.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_wifi_attack/deauth_ctrl.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_wifi_attack/dot11_mgmt.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi_attack.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_wifi_attack_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_wifi/include ${AKN_COMPONENTS}/akn_ble/include
    ${AKN_COMPONENTS}/akn_wifi_attack/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_attack)
target_compile_options(run_ui_wifi_attack_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_wifi_attack_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_wifi_attack_tests PRIVATE unity)
add_test(NAME akn_ui_wifi_attack_tests COMMAND run_ui_wifi_attack_tests)

# The real Net: ARP Spoof app (AKN-0022, ADR-0071): warning/channel/setup/
# editor/confirm/running/result, poison-only and forward modes, RX rewrite,
# restore on stop/exit, open/TX errors and no IP/MAC identifiers in logs.
set(NET_ATTACK_UI_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_net_attack/app_net_attack.c
    ${AKN_COMPONENTS}/akn_net_attack/net_l2.c
    ${AKN_COMPONENTS}/akn_net_attack/net_arp.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_net_attack.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${UI_PORT_SOURCES}
)
set(NET_ATTACK_UI_INCLUDES
    ${NET_ATTACK_INCLUDES}
    ${AKN_COMPONENTS}/akn_wifi/include
    ${AKN_COMPONENTS}/akn_ble/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_net_attack
)
add_executable(run_ui_arp_spoof_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_arp_spoof.c
    ${NET_ATTACK_UI_SOURCES}
)
target_include_directories(run_ui_arp_spoof_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${NET_ATTACK_UI_INCLUDES})
target_compile_options(run_ui_arp_spoof_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_arp_spoof_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_arp_spoof_tests PRIVATE unity)
add_test(NAME akn_ui_arp_spoof_tests COMMAND run_ui_arp_spoof_tests)
akn_narrow_ui_test(ui_narrow_arp_spoof run_ui_arp_spoof_tests)

# The real Net: DNS/DHCP app (AKN-0023, ADR-0072): tool menu, warnings,
# channel picker, DNS setup/rules editor/confirm/run/spoof/restore, DHCP
# setup/confirm/run/stop, open/TX errors and no IP/MAC/domain in logs.
set(NET_DNSDHCP_UI_SOURCES
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_net_dnsdhcp/app_net_dnsdhcp.c
    ${AKN_COMPONENTS}/akn_net_attack/net_l2.c
    ${AKN_COMPONENTS}/akn_net_attack/net_arp.c
    ${AKN_COMPONENTS}/akn_net_attack/net_ip_udp.c
    ${AKN_COMPONENTS}/akn_net_attack/net_dns_spoof.c
    ${AKN_COMPONENTS}/akn_net_attack/net_dhcp_flood.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_net_attack.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${UI_PORT_SOURCES}
)
set(NET_DNSDHCP_UI_INCLUDES
    ${NET_ATTACK_INCLUDES}
    ${AKN_COMPONENTS}/akn_wifi/include
    ${AKN_COMPONENTS}/akn_ble/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_net_attack
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_net_dnsdhcp
)
add_executable(run_ui_dnsdhcp_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_dnsdhcp.c
    ${NET_DNSDHCP_UI_SOURCES}
)
target_include_directories(run_ui_dnsdhcp_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${NET_DNSDHCP_UI_INCLUDES})
target_compile_options(run_ui_dnsdhcp_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_dnsdhcp_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_dnsdhcp_tests PRIVATE unity)
add_test(NAME akn_ui_dnsdhcp_tests COMMAND run_ui_dnsdhcp_tests)
akn_narrow_ui_test(ui_narrow_dnsdhcp run_ui_dnsdhcp_tests)

# The real Wi-Fi Beacon/Probe app on the 240x240 panel (AKN-0007, ADR-0058):
# mode/preset-SSID/channel/rate/duration setup, honest frame-level label,
# explicit confirmation, running counters and channel hops, stop/done/error
# paths and app exit, with the fake attack port and tick source.
add_executable(run_ui_wifi_beacon_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_wifi_beacon.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_beacon/app_wifi_beacon.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_wifi_attack/flood_ctrl.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_wifi_attack/dot11_mgmt.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi_attack.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_diag_stub.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_wifi_beacon_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_wifi_attack/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_attack
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_beacon)
target_compile_options(run_ui_wifi_beacon_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_wifi_beacon_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_wifi_beacon_tests PRIVATE unity)
add_test(NAME akn_ui_wifi_beacon_tests COMMAND run_ui_wifi_beacon_tests)

# The real Wi-Fi Evil Twin app on the 240x240 panel (AKN-0008, ADR-0059):
# SSID/channel/security/password/template setup, manual editors, honest
# confirmation with single-radio warning, running screen, capture storage
# (including busy/error paths and naming), stop and exit, with the fake AP
# port and tick source.
add_executable(run_ui_wifi_evil_twin_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_wifi_evil_twin.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_evil_twin/app_wifi_evil_twin.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_evil_twin/portal_store.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_wifi_attack/portal_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_wifi_attack/portal_ctrl.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi_ap.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_wifi_evil_twin_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_wifi/include ${AKN_COMPONENTS}/akn_ble/include
    ${AKN_COMPONENTS}/akn_wifi_attack/include
    ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_evil_twin)
target_compile_options(run_ui_wifi_evil_twin_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_wifi_evil_twin_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_wifi_evil_twin_tests PRIVATE unity)
add_test(NAME akn_ui_wifi_evil_twin_tests COMMAND run_ui_wifi_evil_twin_tests)

# The real Wi-Fi PMKID / 4-way handshake capture app on the 240x240 panel
# (AKN-0009, ADR-0060): survey target/channel/mode/trigger setup, passive pin
# ring capture, bounded trigger + monitor RX, hashcat 22000 + PCAP export with
# read-back, storage busy, timeout/error/user stops, exit and no-identifier logs.
add_executable(run_ui_wifi_pmkid_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_wifi_pmkid.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_pmkid/app_wifi_pmkid.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_pmkid/pmkid_store.c
    ${AKN_COMPONENTS}/akn_wifi/eapol_core.c
    ${AKN_COMPONENTS}/akn_wifi/wpa22000.c
    ${AKN_COMPONENTS}/akn_wifi/pcap_writer.c
    ${AKN_COMPONENTS}/akn_wifi/capture_core.c
    ${AKN_COMPONENTS}/akn_wifi_attack/trigger_ctrl.c
    ${AKN_COMPONENTS}/akn_wifi_attack/deauth_ctrl.c
    ${AKN_COMPONENTS}/akn_wifi_attack/dot11_mgmt.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi_attack.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_wifi_pmkid_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_wifi/include ${AKN_COMPONENTS}/akn_ble/include
    ${AKN_COMPONENTS}/akn_wifi_attack/include
    ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_pmkid
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wifi_attack)
target_compile_options(run_ui_wifi_pmkid_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_wifi_pmkid_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_wifi_pmkid_tests PRIVATE unity)
add_test(NAME akn_ui_wifi_pmkid_tests COMMAND run_ui_wifi_pmkid_tests)

# akn_ble_attack's pure BLE advertising-spam controller and presets (AKN-0011,
# ADR-0061): payload vectors, scan-vs-TX arbitration, policy/rate/burst stops.
add_executable(run_ble_spam_ctrl_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ble_spam_ctrl.c
    ${AKN_COMPONENTS}/akn_ble_attack/ble_spam_ctrl.c
    ${AKN_COMPONENTS}/akn_ble_attack/adv_build.c
    ${AKN_COMPONENTS}/akn_ble_attack/adv_policy.c
    ${AKN_COMPONENTS}/akn_ble/ble_adv.c
)
target_include_directories(run_ble_spam_ctrl_tests PRIVATE ${BBA_INCLUDES}
    ${AKN_COMPONENTS}/akn_ble/include)
target_compile_options(run_ble_spam_ctrl_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ble_spam_ctrl_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ble_spam_ctrl_tests PRIVATE unity)
add_test(NAME akn_ble_spam_ctrl_tests COMMAND run_ble_spam_ctrl_tests)

# akn_ble_attack's pure BLE connection-flood controller (AKN-0024, ADR-0073):
# policy clamps, owned-target validation, attempt cadence/result callbacks,
# connect timeout cancel, max-attempt and duration/timeout stops, scan arbiter
# and restart cool-down/start-rate limits.
add_executable(run_ble_conn_flood_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ble_conn_flood.c
    ${AKN_COMPONENTS}/akn_ble_attack/conn_flood_ctrl.c
    ${AKN_COMPONENTS}/akn_ble_attack/adv_policy.c
    ${AKN_COMPONENTS}/akn_err/akn_err.c
)
target_include_directories(run_ble_conn_flood_tests PRIVATE ${BBA_INCLUDES}
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_ble_conn_flood_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ble_conn_flood_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ble_conn_flood_tests PRIVATE unity)
add_test(NAME akn_ble_conn_flood_tests COMMAND run_ble_conn_flood_tests)

# akn_ble_gatt's pure GATT explorer core (AKN-0012, ADR-0062): UUID/property
# formatting, service/characteristic model, lines/value format and the
# connection state machine with connect/discovery timeouts.
set(BGATT_INCLUDES ${AKN_COMPONENTS}/akn_ble_gatt/include)
add_executable(run_ble_gatt_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ble_gatt.c
    ${AKN_COMPONENTS}/akn_ble_gatt/gatt_core.c
)
target_include_directories(run_ble_gatt_tests PRIVATE ${BGATT_INCLUDES})
target_compile_options(run_ble_gatt_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ble_gatt_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ble_gatt_tests PRIVATE unity)
add_test(NAME akn_ble_gatt_tests COMMAND run_ble_gatt_tests)

# The real BLE Scanner/Spam app on the 240x240 panel (AKN-0011, ADR-0061):
# scan list/detail (parsed AD fields and beacon detection), spam setup and
# confirmation, running counters, BACK stop + scan resume, duration end, TX
# error, exit while running and a no-identifier log scan.
add_executable(run_ui_ble_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_ble.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ble/app_ble.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_ble_attack/ble_spam_ctrl.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_ble_attack/conn_flood_ctrl.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_ble_attack/adv_build.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../components/akn_ble_attack/adv_policy.c
    ${AKN_COMPONENTS}/akn_ble/ble_adv.c
    ${AKN_COMPONENTS}/akn_ble/ble_svc.c
    ${AKN_COMPONENTS}/akn_ble_gatt/gatt_core.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_ble.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_ble_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_ble/include ${AKN_COMPONENTS}/akn_ble_attack/include
    ${AKN_COMPONENTS}/akn_ble_gatt/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_ble)
target_compile_options(run_ui_ble_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_ble_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_ble_tests PRIVATE unity)
add_test(NAME akn_ui_ble_tests COMMAND run_ui_ble_tests)

# The gcovr report itself is generated by scripts/test_host.sh --coverage
# (invoking gcovr directly) once --coverage has produced .gcda/.gcno files
# via OUR_COVERAGE_FLAGS above; no separate CMake target needed.

# AKN-1403 (ADR-0039): one file of each card format written by the firmware's own pure writers,
# checked by tools/akncard. A writer that changes a format without the tool following fails this
# test. The generator links only the writers it calls.
add_executable(gen_card_fixtures ${CMAKE_CURRENT_SOURCE_DIR}/gen_card_fixtures.c
    ${AKN_COMPONENTS}/akn_lf/lf_log.c ${AKN_COMPONENTS}/akn_onewire/onewire.c
    ${AKN_COMPONENTS}/akn_hid/hid_record.c ${AKN_COMPONENTS}/akn_hid/hid_session.c
    ${AKN_COMPONENTS}/akn_hid/hid_log.c ${AKN_COMPONENTS}/akn_hid/hid_run.c
    ${AKN_COMPONENTS}/akn_hid/hid_script.c ${AKN_COMPONENTS}/akn_hid/hid_policy.c
    ${AKN_COMPONENTS}/akn_hid/hid_keymap.c ${AKN_COMPONENTS}/akn_hid/hid_report.c
    ${AKN_COMPONENTS}/akn_wifi/wifi_log.c ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_ble/ble_svc.c ${AKN_COMPONENTS}/akn_ble/ble_adv.c
    ${AKN_COMPONENTS}/akn_ir/ir_raw.c ${AKN_COMPONENTS}/akn_ir/ir_codec.c
    ${AKN_COMPONENTS}/akn_ir/ir_names.c ${AKN_COMPONENTS}/akn_ir/ir_nec.c
    ${AKN_COMPONENTS}/akn_ir/ir_rc5.c ${AKN_COMPONENTS}/akn_ir/ir_rc6.c
    ${AKN_COMPONENTS}/akn_ir/ir_sirc.c ${AKN_COMPONENTS}/akn_ir/ir_biphase.c
    ${AKN_COMPONENTS}/akn_ir/ir_timing.c
    ${AKN_COMPONENTS}/akn_subghz/subghz_raw.c
    ${AKN_COMPONENTS}/akn_nfc/nfc_dump.c ${AKN_COMPONENTS}/akn_nfc/nfc_ident.c)
target_include_directories(gen_card_fixtures PRIVATE
    ${AKN_COMPONENTS}/akn_err/include ${AKN_COMPONENTS}/akn_lf/include
    ${AKN_COMPONENTS}/akn_onewire/include ${AKN_COMPONENTS}/akn_module/include
    ${AKN_COMPONENTS}/akn_hid/include ${AKN_COMPONENTS}/akn_wifi/include
    ${AKN_COMPONENTS}/akn_ble/include ${AKN_COMPONENTS}/akn_ir/include
    ${AKN_COMPONENTS}/akn_subghz/include ${AKN_COMPONENTS}/akn_nfc/include
    ${AKN_COMPONENTS}/akn_subghz_transport/include ${AKN_COMPONENTS}/akn_hal/include)
target_compile_options(gen_card_fixtures PRIVATE ${OUR_C_FLAGS})
target_link_options(gen_card_fixtures PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
add_test(NAME akn_akncard_fixtures COMMAND ${CMAKE_COMMAND}
    -DGEN=$<TARGET_FILE:gen_card_fixtures>
    -DTOOLS=${CMAKE_CURRENT_SOURCE_DIR}/../../tools
    -DOUT=${CMAKE_CURRENT_BINARY_DIR}/card_fixtures
    -DPY=${Python3_EXECUTABLE}
    -P ${CMAKE_CURRENT_SOURCE_DIR}/run_card_fixtures.cmake)

# AKN-0029 (ADR-0076): pure ESP-NOW helper-node protocol v1 (node_proto.h).
add_executable(run_node_proto_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_node_proto.c
    ${AKN_COMPONENTS}/akn_node_proto/node_proto.c)
target_include_directories(run_node_proto_tests PRIVATE
    ${AKN_COMPONENTS}/akn_node_proto/include ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_node_proto_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_node_proto_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_node_proto_tests PRIVATE unity)
add_test(NAME akn_node_proto_tests COMMAND run_node_proto_tests)

# AKN-0030 (ADR-0077): pure main-side Node Link core (node_link.h).
add_executable(run_node_link_tests ${CMAKE_CURRENT_SOURCE_DIR}/test_node_link.c
    ${AKN_COMPONENTS}/akn_node_link/node_link.c
    ${AKN_COMPONENTS}/akn_node_proto/node_proto.c)
target_include_directories(run_node_link_tests PRIVATE
    ${AKN_COMPONENTS}/akn_node_link/include ${AKN_COMPONENTS}/akn_node_proto/include
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_node_link_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_node_link_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_node_link_tests PRIVATE unity)
add_test(NAME akn_node_link_tests COMMAND run_node_link_tests)

# The real Node: Link app on the host UI test port (AKN-0030): warning,
# discovery, node list, Ping/Status/Scan/Deauth/Beacon flows, timeout and
# exit-while-running, fake ESP-NOW port with canned node replies.
add_executable(run_ui_node_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_node.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_node/app_node.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_node/node_pmkid_save.c
    ${AKN_COMPONENTS}/akn_node_link/node_link.c
    ${AKN_COMPONENTS}/akn_node_proto/node_proto.c
    ${AKN_COMPONENTS}/akn_ble/ble_adv.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_node_link.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_node_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_node_link/include
    ${AKN_COMPONENTS}/akn_node_proto/include
    ${AKN_COMPONENTS}/akn_ble/include
    ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_node)
target_compile_options(run_ui_node_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_node_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_node_tests PRIVATE unity)
add_test(NAME akn_ui_node_tests COMMAND run_ui_node_tests)
akn_narrow_ui_test(ui_narrow_node run_ui_node_tests)

# The real WiFi: WPS PIN app on the host UI test port (AKN-0034, ADR-0082):
# warning, survey WPS target + manual BSSID/channel, split/single modes,
# confirmation, running stages/progress/lockout, BACK stop, result screens
# (DONE/LOCKED/NACK/TIMEOUT/STOPPED), Save to captures/wps_result_NNNN.txt and
# no PIN/PSK/SSID/BSSID in logs.
add_executable(run_ui_wps_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_wps.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wps/app_wps.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wps/wps_store.c
    ${AKN_COMPONENTS}/akn_wifi_attack/wps_pin.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wps_air.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_wifi.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_storage.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_wps_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_wifi/include
    ${AKN_COMPONENTS}/akn_ble/include
    ${AKN_COMPONENTS}/akn_wifi_attack/include
    ${AKN_COMPONENTS}/akn_storage/include
    ${AKN_COMPONENTS}/akn_storage_medium/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_wps)
target_compile_options(run_ui_wps_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_wps_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_wps_tests PRIVATE unity)
add_test(NAME akn_ui_wps_tests COMMAND run_ui_wps_tests)
akn_narrow_ui_test(ui_narrow_wps run_ui_wps_tests)

# AKN-0037 (ADR-0085): pure Web UI HTTP core (parser/route/auth/CSRF/lockout/
# response/pages) and the bounded connection loop over an in-memory fake net.
add_executable(run_web_http_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_web_http_core.c
    ${AKN_COMPONENTS}/akn_webui/web_http_core.c
    ${AKN_COMPONENTS}/akn_records/record_names.c
)
target_include_directories(run_web_http_core_tests PRIVATE
    ${AKN_COMPONENTS}/akn_webui/include ${AKN_COMPONENTS}/akn_records/include
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_web_http_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_web_http_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_web_http_core_tests PRIVATE unity)
add_test(NAME akn_web_http_core_tests COMMAND run_web_http_core_tests)

add_executable(run_web_server_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_web_server_core.c
    ${AKN_COMPONENTS}/akn_webui/web_http_core.c
    ${AKN_COMPONENTS}/akn_webui/web_server_core.c
    ${AKN_COMPONENTS}/akn_records/record_names.c
)
target_include_directories(run_web_server_core_tests PRIVATE
    ${AKN_COMPONENTS}/akn_webui/include ${AKN_COMPONENTS}/akn_records/include
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_web_server_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_web_server_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_web_server_core_tests PRIVATE unity)
add_test(NAME akn_web_server_core_tests COMMAND run_web_server_core_tests)

# AKN-0039 (ADR-0087): shared pure record helpers (whitelist + saved-survey
# parser reused by the Web UI and the Serial CLI).
add_executable(run_record_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_record_core.c
    ${AKN_COMPONENTS}/akn_records/record_names.c
    ${AKN_COMPONENTS}/akn_records/record_survey.c
    ${AKN_COMPONENTS}/akn_wifi/dot11_frame.c
    ${AKN_COMPONENTS}/akn_wifi/sec_audit.c
    ${AKN_COMPONENTS}/akn_wifi/survey.c
    ${AKN_COMPONENTS}/akn_wifi/wifi_log.c
)
target_include_directories(run_record_core_tests PRIVATE
    ${AKN_COMPONENTS}/akn_records/include ${AKN_COMPONENTS}/akn_wifi/include
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_record_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_record_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_record_core_tests PRIVATE unity)
add_test(NAME akn_record_core_tests COMMAND run_record_core_tests)

# AKN-0039 (ADR-0087): pure Serial CLI core over a fake I/O and fake service
# layer (line editing, tokenizer, command table, whitelist/traversal, cat cap,
# survey table, reboot confirmation, bounded/UTF-8-safe output frames).
add_executable(run_cli_core_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_cli_core.c
    ${AKN_COMPONENTS}/akn_cli/cli_core.c
    ${AKN_COMPONENTS}/akn_records/record_names.c
)
target_include_directories(run_cli_core_tests PRIVATE
    ${AKN_COMPONENTS}/akn_cli/include ${AKN_COMPONENTS}/akn_records/include
    ${AKN_COMPONENTS}/akn_err/include)
target_compile_options(run_cli_core_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_cli_core_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_cli_core_tests PRIVATE unity)
add_test(NAME akn_cli_core_tests COMMAND run_cli_core_tests)

# The real Web: UI app on the host UI test port (AKN-0037, ADR-0085):
# warning, running screen (SSID/password/address/clients/last request), tick
# refresh, BACK stop, open failure safe message, exit and no password in logs.
add_executable(run_ui_webui_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_webui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_webui/app_webui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_webui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_webui_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_webui/include
    ${AKN_COMPONENTS}/akn_wifi/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_webui)
target_compile_options(run_ui_webui_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_webui_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_webui_tests PRIVATE unity)
add_test(NAME akn_ui_webui_tests COMMAND run_ui_webui_tests)
add_executable(run_ui_narrow_webui_tests
    ${CMAKE_CURRENT_SOURCE_DIR}/test_ui_narrow_webui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_webui/app_webui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_webui.c
    ${CMAKE_CURRENT_SOURCE_DIR}/port/ui_port_narrow.c
    ${UI_PORT_SOURCES}
)
target_include_directories(run_ui_narrow_webui_tests BEFORE PRIVATE ${UI_PORT_INCLUDES}
    ${AKN_COMPONENTS}/akn_webui/include
    ${AKN_COMPONENTS}/akn_wifi/include
    ${CMAKE_CURRENT_SOURCE_DIR}/../../apps/app_webui)
target_compile_options(run_ui_narrow_webui_tests PRIVATE ${OUR_C_FLAGS})
target_link_options(run_ui_narrow_webui_tests PRIVATE ${OUR_SANITIZER_FLAGS} ${OUR_COVERAGE_FLAGS})
target_link_libraries(run_ui_narrow_webui_tests PRIVATE unity)
add_test(NAME akn_ui_narrow_webui_tests COMMAND run_ui_narrow_webui_tests)

