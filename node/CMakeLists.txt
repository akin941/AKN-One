cmake_minimum_required(VERSION 3.22.1)

# AKN ONE V2 helper-node firmware (AKN-0029, ADR-0076). Separate ESP-IDF
# project for the ESP32-C3 Super Mini: only the pure shared cores from the
# repository are compiled in (akn_node_proto + akn_err as components, plus
# dot11_mgmt.c by path in akn_node); the main firmware's components/apps are
# not part of this build.
set(EXTRA_COMPONENT_DIRS
    "${CMAKE_CURRENT_LIST_DIR}/components"
    "${CMAKE_CURRENT_LIST_DIR}/../components/akn_err"
    "${CMAKE_CURRENT_LIST_DIR}/../components/akn_node_proto")

include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(akn-node)

if(NOT IDF_TARGET STREQUAL "esp32c3")
    message(FATAL_ERROR
        "akn-node targets the ESP32-C3 only: build with -DIDF_TARGET=esp32c3 "
        "(scripts/build_node.sh); got IDF_TARGET='${IDF_TARGET}'")
endif()
