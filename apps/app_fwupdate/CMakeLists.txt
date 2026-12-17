# Firmware Update (AKN-1505, ADR-0040, ADR-0042): arm the fwstage volume over USB, check the
# staged firmware.bin, and apply it only on the owner's confirmation; the rollback story when it
# opens. No capability gate: the USB port and the flash are onboard.
idf_component_register(SRCS "app_fwupdate.c"
    REQUIRES akn_app akn_ui akn_gfx akn_event akn_fwupdate akn_log akn_diag freertos
    WHOLE_ARCHIVE)
