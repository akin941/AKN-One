# Test substitute for components/akn_lab_transport (ADR-0023 §2): the test-only pad
# model behind the production API. Test image only.
idf_component_register(
    SRCS
        "lab_transport_fake.c"
        "../../../../fake/fake_lab.c"
    INCLUDE_DIRS
        "../../../../../components/akn_lab_transport/include"
    PRIV_INCLUDE_DIRS
        "../../../../fake"
    REQUIRES
        akn_err
        akn_board
        akn_module
    PRIV_REQUIRES
        akn_log
        akn_module_transport
        akn_nfc_transport
        esp_timer
        freertos
)
