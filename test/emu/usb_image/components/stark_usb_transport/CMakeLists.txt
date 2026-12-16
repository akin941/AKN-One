# Test substitute for components/stark_usb_transport (STARK-1204, ADR-0037): the same API,
# answered by a modelled host instead of a USB bus, so the HID service and app run in the
# emulator. USB test image only. Steered by the GDB pokes emu_usb_scene and emu_usb_after
# (scripts/test_emu.py POKE_VARS).
idf_component_register(
    SRCS
        "usb_transport_fake.c"
    INCLUDE_DIRS
        "../../../../../components/stark_usb_transport/include"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        freertos
)
