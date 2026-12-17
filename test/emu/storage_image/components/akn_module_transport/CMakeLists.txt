# Test substitute for components/akn_module_transport (ADR-0021 §6): the
# test-only fake 24C02 behind the production API. Test image only.
idf_component_register(
    SRCS
        "module_transport_fake.c"
        "../../../../fake/fake_24c02.c"
        "module_traffic.c"
    INCLUDE_DIRS
        "../../../../../components/akn_module_transport/include"
    PRIV_INCLUDE_DIRS
        "../../../../fake"
        "../../../../../components/akn_module/include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        akn_log
        akn_module
        freertos
)
