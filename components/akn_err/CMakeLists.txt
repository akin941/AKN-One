idf_component_register(
    SRCS
        "akn_err.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
)

# Ensure exhaustive switch in akn_err_str() is enforced at compile time.
# Adding an enum value without a corresponding case will produce a build error.
target_compile_options(${COMPONENT_LIB} PRIVATE
    -Wswitch-enum
    -Werror=switch-enum
)