# Strict warnings on our own code only (TESTING.md §3, AKN-0100): every
# component under components/, apps/ and main/ of the repository at
# AKN_ROOT — never a vendor component (selected by directory: a name
# pattern would also catch ESP-IDF's own app_update). ESP-IDF already makes
# warnings errors, so these fail the build. Included after project() by every
# firmware project: the production one (root CMakeLists.txt) and the
# emulator storage test image (test/emu/storage_image, ADR-0018), so both
# compile our sources identically; the test image's own medium substitute
# lives under test/ and gets the same flags through AKN_EXTRA_STRICT_DIRS.
#
# -Wundef is deliberately absent: ESP-IDF's public headers test unset
# CONFIG_ symbols with #if, so it fires ~1000 times inside vendor headers our
# sources include (evidence: TESTING.md §3). The host build keeps -Wundef for
# every pure core.
set(AKN_STRICT_WARNINGS -Wshadow -Wconversion -Wdouble-promotion)
idf_build_get_property(akn_build_components BUILD_COMPONENTS)
foreach(akn_comp IN LISTS akn_build_components)
    idf_component_get_property(akn_dir ${akn_comp} COMPONENT_DIR)
    set(akn_ours FALSE)
    if(akn_dir MATCHES "^${AKN_ROOT}/(components|apps|main)(/|$)")
        set(akn_ours TRUE)
    endif()
    foreach(akn_extra IN LISTS AKN_EXTRA_STRICT_DIRS)
        if(akn_dir STREQUAL akn_extra)
            set(akn_ours TRUE)
        endif()
    endforeach()
    if(akn_ours)
        idf_component_get_property(akn_lib ${akn_comp} COMPONENT_LIB)
        get_target_property(akn_lib_type ${akn_lib} TYPE)
        if(NOT akn_lib_type STREQUAL "INTERFACE_LIBRARY")
            target_compile_options(${akn_lib} PRIVATE ${AKN_STRICT_WARNINGS})
        endif()
    endif()
endforeach()
