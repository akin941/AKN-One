# The fwstage volume over the native USB port as one MSC interface (STARK-1504, ADR-0042): the only
# code that exposes storage over USB, through espressif/esp_tinyusb's MSC storage (idf_component.yml,
# the same pin as stark_usb_transport). Installed only by stark_fwupdate when the owner arms the
# Firmware Update app. Layer 1 in scripts/check_layers.py: a hardware port.
idf_component_register(
    SRCS
        "usb_msc_hw.c"
    INCLUDE_DIRS
        "include"
    REQUIRES
        stark_err
    PRIV_REQUIRES
        freertos
        fatfs
        wear_levelling
        esp_partition
)
# NOTE: esp_tinyusb answers SCSI INQUIRY with fixed "TinyUSB" / "TEST MSC Storage" strings and
# offers no hook; the linker routes the stack's call to this component's own answer instead
# (__wrap_tud_msc_inquiry_cb), so the host sees "STARK" / "STARK ONE stage" (ADR-0042 §3).
target_link_libraries(${COMPONENT_LIB} INTERFACE "-Wl,--wrap=tud_msc_inquiry_cb")
