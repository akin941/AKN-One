# Firmware Update (STARK-1505, ADR-0040, ADR-0042): arm the fwstage volume over USB, check the
# staged firmware.bin, and apply it only on the owner's confirmation; the rollback story when it
# opens. No capability gate: the USB port and the flash are onboard.
idf_component_register(SRCS "app_fwupdate.c"
    REQUIRES stark_app stark_ui stark_gfx stark_event stark_fwupdate stark_log stark_diag freertos
    WHOLE_ARCHIVE)
