# The native USB port as a HID keyboard (STARK-1204, ADR-0036): the only code that calls the USB
# stack, espressif/esp_tinyusb (idf_component.yml, pinned). Installed only by stark_hid when the
# user arms the keyboard. The emulator USB test image substitutes this component with a fake
# host (test/emu/usb_image/components). Layer 1 in scripts/check_layers.py: a hardware port.
idf_component_register(
    SRCS
        "usb_transport_hw.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        freertos
)
