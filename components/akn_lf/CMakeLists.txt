# The LF lab module (AKN-1101…1105, ADR-0034/0035). Pure, host-tested cores: Manchester
# demodulation of the envelope's edge durations (lf_demod.c), EM4100 framing (em4100.c), HID Prox
# FSK2a with the H10301 format (hid_prox.c), the module-owner decision (lf_mod.c) and the read and
# 1-Wire scan sessions (lf_session.c). akn_lf.c binds them to akn_module, the transport and
# FreeRTOS (target and emulator). L3: the pure cores stay host-testable.
idf_component_register(
    SRCS
        "lf_demod.c"
        "em4100.c"
        "hid_prox.c"
        "lf_mod.c"
        "lf_session.c"
        "lf_log.c"
        "akn_lf.c"
    INCLUDE_DIRS
        "include"
    LDFRAGMENTS
        "linker.lf"
    REQUIRES
        akn_err
        akn_module
        akn_onewire
    PRIV_REQUIRES
        akn_lf_transport
        akn_log
        freertos
)
