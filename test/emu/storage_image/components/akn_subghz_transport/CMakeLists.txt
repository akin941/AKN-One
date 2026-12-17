# Test substitute for components/akn_subghz_transport (ADR-0022 §3): the
# test-only fake CC1101 behind the production API. Test image only.
idf_component_register(
    SRCS
        "subghz_transport_fake.c"
        "../../../../fake/fake_cc1101.c"
    INCLUDE_DIRS
        "../../../../../components/akn_subghz_transport/include"
    PRIV_INCLUDE_DIRS
        "../../../../fake"
    REQUIRES
        akn_err
        akn_module
    PRIV_REQUIRES
        freertos
)
