# Test substitute for components/akn_usb_msc (AKN-1204/ADR-0037, AKN-0003/ADR-0051): the same
# API, a modelled volume host instead of a USB bus, so the Storage app's USB export path runs
# in the emulator. USB test image only.
idf_component_register(
    SRCS
        "usb_msc_fake.c"
    INCLUDE_DIRS
        "../../../../../components/akn_usb_msc/include"
    REQUIRES
        akn_err
    PRIV_REQUIRES
        freertos
        fatfs
        wear_levelling
        esp_partition
)
