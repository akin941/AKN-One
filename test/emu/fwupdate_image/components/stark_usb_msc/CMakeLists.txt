# Test substitute for components/stark_usb_msc (STARK-1506, ADR-0044): the same API, with a modelled
# host instead of a USB bus, so the Firmware Update app and service run their whole path in the
# emulator. fwupdate test image only. Steered by the GDB poke emu_fw_file (scripts/test_emu.py).
idf_component_register(
    SRCS
        "usb_msc_fake.c"
    INCLUDE_DIRS
        "../../../../../components/stark_usb_msc/include"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        freertos
        fatfs
        wear_levelling
        esp_partition
)
