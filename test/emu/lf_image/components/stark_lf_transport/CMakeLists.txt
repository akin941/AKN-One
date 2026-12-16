# Test substitute for components/stark_lf_transport (STARK-1104, ADR-0035): the same
# read-only API, answered by the generated 125 kHz edge lists (test/fake/fake_lf_vectors.h)
# and the modelled 1-Wire bus (test/fake/fake_onewire.c) instead of a coil and a line, so the
# service and the app run in the emulator. LF test image only. Steered by the GDB poke
# emu_lf_scene (scripts/test_emu.py POKE_VARS).
idf_component_register(
    SRCS
        "lf_transport_fake.c"
        "../../../../fake/fake_onewire.c"
    INCLUDE_DIRS
        "../../../../../components/stark_lf_transport/include"
    PRIV_INCLUDE_DIRS
        "../../../../fake"
        "../../../../../components/stark_lf/include"
    REQUIRES
        stark_err
        stark_module
    PRIV_REQUIRES
        freertos
)
